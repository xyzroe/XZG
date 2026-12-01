#include "mqtt.h"
#include "config.h"
#include "chip.h"
#include "uarts.h"
#include "zb_ctl.h"
#include "api.h"
#include "per.h"
#include "timesync.h"
#include "radio_info.h"
#include "wifi.h"
#include "eth.h"

#define TAG "mqtt"

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;
extern MqttConfigStruct mqttCfg;
extern ThisConfigStruct hwConfig;

static esp_mqtt_client_handle_t s_client;
static bool s_suspended; // flash mode: publishes are dropped
static TaskHandle_t s_pub_task;

// esp-mqtt keeps config strings by pointer, so they live in static storage
// and are rebuilt from mqttCfg on every start
static char s_uri[80];                         // mqtt://<server>:<port>
static char s_client_id[64];                   // <deviceId>-mqtt
static char s_topic_status[64];                // <topic>/status (availability, retained)
static char s_topic_state[64];                 // <topic>/state
static char s_topic_cmd[64];                   // <topic>/cmd/+

static void publish_state(void);
static bool s_discovery_sent, s_homed_sent; // HA discovery: retained, once per boot (+ again on HA birth message)
static char s_topic_hastatus[MAX_DEV_ID_LONG + 40]; // <ha_prefix>/status
static uint32_t s_connects;

void mqtt_suspend(bool on) { s_suspended = on; }

// All publishes go through here: while suspended (flash mode) they are dropped.
static uint32_t s_pub_count, s_rx_count, s_connected_ms;

static int suspendable_publish(esp_mqtt_client_handle_t c, const char *topic, const char *data, int qos, int retain)
{
    if (s_suspended)
    {
        return -1;
    }
    int id = esp_mqtt_client_publish(c, topic, data, 0, qos, retain);
    if (id >= 0)
    {
        s_pub_count++;
    }
    return id;
}

bool mqtt_log_ready(void)
{
    return s_client != NULL && vars.mqttConn && !s_suspended;
}

bool mqtt_publish_log(const char *topic, const char *data, int len)
{
    esp_mqtt_client_handle_t c = s_client;
    if (c == NULL || !vars.mqttConn || s_suspended)
    {
        return false;
    }
    return esp_mqtt_client_publish(c, topic, data, len, 0, 0) >= 0;
}

const char *mqtt_base_topic(void) { return mqttCfg.topic; }

void mqtt_stats(mqtt_stats_t *out)
{
    out->connected_ms = vars.mqttConn ? s_connected_ms : 0;
    out->published = s_pub_count;
    out->received = s_rx_count;
}

static bool topic_is(const esp_mqtt_event_handle_t event, const char *topic)
{
    size_t len = strlen(topic);
    return (size_t)event->topic_len == len && strncmp(event->topic, topic, len) == 0;
}

static void publish_json(esp_mqtt_client_handle_t c, const char *topic, cJSON *obj, int retain)
{
    char *s = cJSON_PrintUnformatted(obj);
    if (s)
    {
        suspendable_publish(c, topic, s, 0, retain);
        free(s);
    }
}

typedef enum { CMD_RST, CMD_BSL, CMD_REJOIN, CMD_RESTART, CMD_NIGHT, CMD_LEDPWR, CMD_LEDUSB } cmd_t;

// One row = one HA entity (and, for buttons/switches, one <topic>/cmd/<cmd> topic).
// sensors: fld = key of the state JSON; switches: fld = bool key of the state JSON
static const struct
{
    const char *comp, *id, *name, *fld, *cmd, *unit, *cla, *cat, *icon;
} s_ents[] = {
    {"sensor", "temp", "Temperature", "temp", NULL, "\u00b0C", "temperature", NULL, NULL},
    {"sensor", "cpu", "CPU load", "cpu", NULL, "%", NULL, "diagnostic", "mdi:cpu-32-bit"},
    {"sensor", "heap", "Free heap", "heap", NULL, "kB", NULL, "diagnostic", "mdi:memory"},
    {"sensor", "uptime", "Uptime", "uptime", NULL, "s", "duration", "diagnostic", NULL},
    {"sensor", "rssi", "Wi-Fi signal", "rssi", NULL, "dBm", "signal_strength", "diagnostic", NULL},
    {"sensor", "ip", "IP address", "ip", NULL, NULL, NULL, "diagnostic", "mdi:ip-network"},
    {"sensor", "fw", "Firmware", "ver", NULL, NULL, NULL, "diagnostic", "mdi:chip"},
    {"sensor", "radio", "Radio firmware", "radio", NULL, NULL, NULL, "diagnostic", "mdi:zigbee"},
    {"sensor", "clients", "Bridge clients", "clients", NULL, NULL, NULL, NULL, "mdi:lan-connect"},
    {"button", "rst", "Restart radio", NULL, "rst", NULL, "restart", NULL, NULL},
    {"button", "rejoin", "Router rejoin", NULL, "rejoin", NULL, NULL, NULL, "mdi:router-wireless"},
    {"button", "bsl", "Enter bootloader", NULL, "bsl", NULL, NULL, "config", "mdi:flash"},
    {"button", "restart", "Restart ESP", NULL, "restart", NULL, "restart", "config", NULL},
    {"switch", "night", "Night mode", "night", "night", NULL, NULL, "config", "mdi:weather-night"},
    {"switch", "ledpwr", "Power LED off", "ledPwr", "ledpwr", NULL, NULL, "config", "mdi:led-off"},
    {"switch", "ledusb", "USB LED off", "ledUsb", "ledusb", NULL, NULL, "config", "mdi:led-off"},
};
#define N_ENTS (sizeof(s_ents) / sizeof(s_ents[0]))

static const char *const s_cmds[] = {[CMD_RST] = "rst", [CMD_BSL] = "bsl", [CMD_REJOIN] = "rejoin", [CMD_RESTART] = "restart",
                                     [CMD_NIGHT] = "night", [CMD_LEDPWR] = "ledpwr", [CMD_LEDUSB] = "ledusb"};

static const char *ip_now(void) { return vars.connectedEther ? getEthIpAddress() : getWifiIpAddress(); }

// shared HA device block: all entities group under one device
static cJSON *device_block(void)
{
    cJSON *d = cJSON_CreateObject();
    cJSON *ids = cJSON_AddArrayToObject(d, "ids");
    cJSON_AddItemToArray(ids, cJSON_CreateString(systemCfg.deviceId));
    cJSON_AddStringToObject(d, "name", systemCfg.deviceId);
    cJSON_AddStringToObject(d, "mf", hwConfig.vendor[0] ? hwConfig.vendor : "XZG");
    if (hwConfig.board[0])
    {
        cJSON_AddStringToObject(d, "mdl", hwConfig.board);
    }
    cJSON_AddStringToObject(d, "sw", VERSION);
    char url[48];
    snprintf(url, sizeof(url), "http://%s", ip_now());
    cJSON_AddStringToObject(d, "cu", url);
    return d;
}

static void publish_discovery(esp_mqtt_client_handle_t c)
{
    char topic[MAX_DEV_ID_LONG + 64], buf[80];
    for (size_t i = 0; i < N_ENTS; i++)
    {
        const typeof(s_ents[0]) *e = &s_ents[i];
        cJSON *o = cJSON_CreateObject();
        if (o == NULL)
        {
            return;
        }
        snprintf(buf, sizeof(buf), "%s-%s", systemCfg.deviceId, e->id);
        cJSON_AddStringToObject(o, "name", e->name);
        cJSON_AddStringToObject(o, "uniq_id", buf);
        cJSON_AddStringToObject(o, "avty_t", s_topic_status);
        if (e->cat)
        {
            cJSON_AddStringToObject(o, "ent_cat", e->cat);
        }
        if (e->icon)
        {
            cJSON_AddStringToObject(o, "ic", e->icon);
        }
        if (e->cla)
        {
            cJSON_AddStringToObject(o, "dev_cla", e->cla);
        }
        if (e->fld)
        {
            cJSON_AddStringToObject(o, "stat_t", s_topic_state);
            snprintf(buf, sizeof(buf), e->cmd ? "{{ 'ON' if value_json.%s else 'OFF' }}" : "{{ value_json.%s }}", e->fld);
            cJSON_AddStringToObject(o, "val_tpl", buf);
        }
        if (e->unit)
        {
            cJSON_AddStringToObject(o, "unit_of_meas", e->unit);
        }
        if (e->cmd)
        {
            snprintf(buf, sizeof(buf), "%s/cmd/%s", mqttCfg.topic, e->cmd);
            cJSON_AddStringToObject(o, "cmd_t", buf);
        }
        cJSON_AddItemToObject(o, "dev", device_block());
        snprintf(topic, sizeof(topic), "%s/%s/%s/%s/config", mqttCfg.haPrefix, e->comp, systemCfg.deviceId, e->id);
        publish_json(c, topic, o, 1);
        cJSON_Delete(o);
    }
}

static bool payload_on(const esp_mqtt_event_handle_t ev)
{
    return (ev->data_len == 2 && strncasecmp(ev->data, "on", 2) == 0) || (ev->data_len == 4 && strncasecmp(ev->data, "true", 4) == 0) ||
           (ev->data_len == 1 && ev->data[0] == '1');
}

// <topic>/cmd/<name>; buttons ignore the payload, switches take ON/OFF (also true/false/1/0)
static void handle_cmd(const esp_mqtt_event_handle_t event)
{
    if (s_suspended)
    {
        ESP_LOGD(TAG, "cmd ignored, flash mode");
        return;
    }
    size_t pl = strlen(mqttCfg.topic) + 5; // "<topic>/cmd/"
    int cmd = -1;
    for (size_t i = 0; i < sizeof(s_cmds) / sizeof(s_cmds[0]); i++)
    {
        if ((size_t)event->topic_len == pl + strlen(s_cmds[i]) && strncmp(event->topic + pl, s_cmds[i], strlen(s_cmds[i])) == 0)
        {
            cmd = (int)i;
        }
    }
    ESP_LOGI(TAG, "cmd %d", cmd);
    switch (cmd)
    {
    case CMD_RST:
    case CMD_BSL:
    case CMD_REJOIN:
    {
        zb_seq_t seq = cmd == CMD_RST ? ZB_SEQ_RESET : cmd == CMD_BSL ? ZB_SEQ_BSL : ZB_SEQ_REJOIN;
        if (!zb_ctl_has_seq(0, seq) || zb_ctl_is_busy(0))
        {
            ESP_LOGW(TAG, "cmd refused (no sequence / busy)");
            break;
        }
        if (seq == ZB_SEQ_BSL)
        {
            uarts_exclusive(true); // same as the web: no new clients, MQTT paused
        }
        zb_ctl_run_async(0, seq);
        break;
    }
    case CMD_RESTART:
        schedule_restart();
        break;
    case CMD_NIGHT:
    case CMD_LEDPWR:
    case CMD_LEDUSB:
    {
        bool on = payload_on(event);
        if (cmd == CMD_NIGHT)
        {
            systemCfg.nmEnable = on;
        }
        else if (cmd == CMD_LEDPWR)
        {
            systemCfg.disableLedPwr = on;
        }
        else
        {
            systemCfg.disableLedUSB = on;
        }
        saveSystemConfig(&systemCfg);
        per_apply_config();
        timesync_apply();
        publish_state(); // reflect at once
        break;
    }
    default:
        ESP_LOGD(TAG, "ignored topic %.*s", event->topic_len, event->topic);
    }
}

static void publish_homed_discovery(esp_mqtt_client_handle_t c);

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = event_data;
    esp_mqtt_client_handle_t client = event->client;
    switch ((esp_mqtt_event_id_t)event_id)
    {
    case MQTT_EVENT_CONNECTED:
        vars.mqttConn = true;
        s_connected_ms = (uint32_t)(esp_timer_get_time() / 1000);
        ESP_LOGI(TAG, "connected");
        suspendable_publish(client, s_topic_status, "online", 0, 1);
        s_connects++;
        esp_mqtt_client_subscribe(client, s_topic_cmd, 0);
        if (mqttCfg.discovery)
        {
            esp_mqtt_client_subscribe(client, s_topic_hastatus, 0); // HA birth message
        }
        if (mqttCfg.discovery && !s_discovery_sent)
        {
            publish_discovery(client); // retained, broker keeps it
            s_discovery_sent = true;
        }
        if (mqttCfg.homed && !s_homed_sent)
        {
            publish_homed_discovery(client);
            s_homed_sent = true;
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        vars.mqttConn = false;
        ESP_LOGI(TAG, "disconnected");
        break;
    case MQTT_EVENT_DATA:
        s_rx_count++;
        if (topic_is(event, s_topic_hastatus))
        {
            if (event->data_len == 6 && strncmp(event->data, "online", 6) == 0 && mqttCfg.discovery)
            {
                publish_discovery(client); // HA restarted: re-announce
            }
        }
        else
        {
            handle_cmd(event);
        }
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "error type %d", event->error_handle ? event->error_handle->error_type : -1);
        break;
    default:
        ESP_LOGD(TAG, "event %d", event_id);
        break;
    }
}

// {"temp","cpu","heap"(free kB),"uptime"(s),"clients","ip","link","rssi"(wifi only),"ver","radio","night","ledPwr","ledUsb","reconn"}
static void publish_state(void)
{
    float chip_c;
    cJSON *o = cJSON_CreateObject();
    if (o == NULL)
    {
        return;
    }
    if (chip_temperature(&chip_c))
    {
        cJSON_AddNumberToObject(o, "temp", chip_c + (int8_t)hwConfig.tempOffset);
    }
    else
    {
        cJSON_AddNullToObject(o, "temp");
    }
    cJSON_AddNumberToObject(o, "cpu", chip_cpu_load());
    cJSON_AddNumberToObject(o, "heap", esp_get_free_heap_size() / 1024);
    cJSON_AddNumberToObject(o, "uptime", (int)(esp_timer_get_time() / 1000000LL));
    cJSON_AddNumberToObject(o, "clients", uarts_clients());
    cJSON_AddStringToObject(o, "ip", ip_now());
    cJSON_AddStringToObject(o, "link", vars.connectedEther ? "eth" : "wifi");
    if (vars.connectedWifi)
    {
        cJSON_AddNumberToObject(o, "rssi", wifi_get_rssi());
    }
    cJSON_AddStringToObject(o, "ver", VERSION);
    cJSON *r = radio_info_json(0, RADIO_OP_CACHED);
    const cJSON *rv = r ? cJSON_GetObjectItem(r, "valid") : NULL;
    const cJSON *rf = r ? cJSON_GetObjectItem(r, "fw") : NULL;
    const cJSON *rt = r ? cJSON_GetObjectItem(r, "type") : NULL;
    if (cJSON_IsTrue(rv) && cJSON_IsString(rf) && rf->valuestring[0])
    {
        char rb[64];
        snprintf(rb, sizeof(rb), "%s %s", cJSON_IsString(rt) ? rt->valuestring : "", rf->valuestring);
        cJSON_AddStringToObject(o, "radio", rb);
    }
    else
    {
        cJSON_AddNullToObject(o, "radio");
    }
    cJSON_Delete(r);
    cJSON_AddBoolToObject(o, "night", systemCfg.nmEnable);
    cJSON_AddBoolToObject(o, "nightOn", per_night_active());
    cJSON_AddBoolToObject(o, "ledPwr", systemCfg.disableLedPwr);
    cJSON_AddBoolToObject(o, "ledUsb", systemCfg.disableLedUSB);
    cJSON_AddNumberToObject(o, "reconn", s_connects ? s_connects - 1 : 0);

    publish_json(s_client, s_topic_state, o, 0);
    cJSON_Delete(o);
}

static void mqtt_periodic_task(void *arg)
{
    (void)arg;
    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(MAX(mqttCfg.updateInt, 1) * 1000));
        if (s_client == NULL || s_suspended)
        {
            continue; // flash mode: skip the cycle
        }
        publish_state();
    }
}

// HOMEd Custom: one command registers (or refreshes) this device in its database with every
// binding in place. Idempotent: updateDevice matches the device by name and adds it when new.
static void publish_homed_discovery(esp_mqtt_client_handle_t c)
{
    char id[40], topic_cmd[64];
    size_t n = 0;
    for (const char *p = systemCfg.deviceId; *p && n < sizeof(id) - 1; p++, n++)
    {
        id[n] = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : '_';
    }
    id[n] = 0;

    cJSON *root = cJSON_CreateObject();
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON *bindings = cJSON_AddObjectToObject(d, "bindings");
    cJSON *b = cJSON_AddObjectToObject(bindings, "temperature");
    cJSON_AddStringToObject(b, "inTopic", s_topic_state);
    cJSON_AddStringToObject(b, "inPattern", "{{ json.temp }}");
    cJSON *ex = cJSON_AddArrayToObject(d, "exposes");
    cJSON_AddItemToArray(ex, cJSON_CreateString("temperature"));
    cJSON *opt = cJSON_AddObjectToObject(d, "options");
    static const struct
    {
        const char *prop;
        const char *cmd;
        const char *label;
        const char *fld; // state JSON field mirrored back as on/off (NULL: write-only button)
    } sw[] = {{"switch", "rst", "Restart radio", NULL}, {"switch_1", "bsl", "Enter bootloader", NULL}, {"switch_2", "rejoin", "Router rejoin", NULL},
              {"switch_3", "restart", "Restart ESP", NULL}, {"switch_4", "night", "Night mode", "night"},
              {"switch_5", "ledpwr", "Power LED off", "ledPwr"}, {"switch_6", "ledusb", "USB LED off", "ledUsb"}};
    for (size_t i = 0; i < sizeof(sw) / sizeof(sw[0]); i++)
    {
        snprintf(topic_cmd, sizeof(topic_cmd), "%s/cmd/%s", mqttCfg.topic, sw[i].cmd);
        cJSON *o = cJSON_AddObjectToObject(bindings, sw[i].prop);
        cJSON_AddStringToObject(o, "outTopic", topic_cmd);
        if (sw[i].fld)
        {
            char pat[56];
            snprintf(pat, sizeof(pat), "{{ json.%s }}", sw[i].fld);
            cJSON_AddStringToObject(o, "inTopic", s_topic_state);
            cJSON_AddStringToObject(o, "inPattern", pat);
        }
        cJSON_AddItemToArray(ex, cJSON_CreateString(sw[i].prop));
        cJSON *op = cJSON_AddObjectToObject(opt, sw[i].prop);
        cJSON_AddStringToObject(op, "name", sw[i].label);
    }
    cJSON_AddStringToObject(d, "id", id);
    cJSON_AddStringToObject(d, "name", systemCfg.deviceId);
    cJSON_AddBoolToObject(d, "real", true);
    cJSON_AddStringToObject(d, "availabilityTopic", s_topic_status);
    cJSON_AddStringToObject(d, "availabilityPattern", "{{ online if value == online else offline }}");
    cJSON_AddStringToObject(root, "action", "updateDevice");
    cJSON_AddStringToObject(root, "device", systemCfg.deviceId);

    char *js = cJSON_PrintUnformatted(root);
    if (js)
    {
        snprintf(topic_cmd, sizeof(topic_cmd), "%s/command/custom", mqttCfg.homedPrefix);
        suspendable_publish(c, topic_cmd, js, 0, 0); // a command: not retained
        free(js);
    }
    cJSON_Delete(root);
}
void mqtt_start(void)
{
    if (!mqttCfg.enable)
    {
        ESP_LOGI(TAG, "disabled in config");
        return;
    }

    snprintf(s_uri, sizeof(s_uri), "mqtt://%s:%d", mqttCfg.server, mqttCfg.port);
    snprintf(s_client_id, sizeof(s_client_id), "%s-mqtt", systemCfg.deviceId);
    snprintf(s_topic_status, sizeof(s_topic_status), "%s/status", mqttCfg.topic);
    snprintf(s_topic_state, sizeof(s_topic_state), "%s/state", mqttCfg.topic);

    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s/cmd/+", mqttCfg.topic);
    snprintf(s_topic_hastatus, sizeof(s_topic_hastatus), "%s/status", mqttCfg.haPrefix);

    if (s_client != NULL)
    {
        ESP_LOGI(TAG, "restarting with new config");
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = s_uri,
        .credentials.client_id = s_client_id,
        .session =
        {
            .keepalive = 30,
            .last_will = {.topic = s_topic_status, .msg = "offline", .qos = 0, .retain = 1},
        },
        .network.reconnect_timeout_ms = (mqttCfg.reconnectInt < 5 ? 5 : mqttCfg.reconnectInt) * 1000,
    };
    if (mqttCfg.user[0])
    {
        cfg.credentials.username = mqttCfg.user;
    }
    if (mqttCfg.pass[0])
    {
        cfg.credentials.authentication.password = mqttCfg.pass;
    }

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL)
    {
        ESP_LOGE(TAG, "client init failed");
        return;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_client);
    ESP_LOGI(TAG, "started, broker %s, client id %s", s_uri, s_client_id);

    if (s_pub_task != NULL)
    {
        vTaskDelete(s_pub_task);
        s_pub_task = NULL;
    }
    if (mqttCfg.updateInt > 0)
    {
        if (xTaskCreate(mqtt_periodic_task, "mqtt_pub", 4096, NULL, 4, &s_pub_task) != pdPASS)
        {
            ESP_LOGE(TAG, "periodic task create failed");
            s_pub_task = NULL;
        }
    }
}
