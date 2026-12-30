#include "sdkconfig.h"
#include "mqtt.h"
#include "net6.h"
#include "eth.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "zigbee_glue.h"
#include "ble_glue.h"
#include "ir_glue.h"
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
#include "fwupdate.h"
#if CONFIG_XZG_ZIGBEE
#include "mqtt_stream.h"
#endif
#include "automation_api.h"
#include "automation_glue.h"
#if CONFIG_XZG_AUTOMATION
#define MQTT_AU_ON 1
#else
#define MQTT_AU_ON 0
#endif

#define TAG "mqtt"

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;
extern MqttConfigStruct mqttCfg;
extern ThisConfigStruct hwConfig;

static esp_mqtt_client_handle_t s_client;
static volatile bool s_force_rc; // set by mqtt_reconnect_now(): reconnect at once after the disconnect
static bool s_suspended; // flash mode: publishes are dropped
static TaskHandle_t s_pub_task;

// esp-mqtt keeps config strings by pointer, so they live in static storage
// and are rebuilt from mqttCfg on every start
static char s_uri[88];                         // mqtt://<server>:<port>, IPv6 literal in []
static char s_client_id[64];                   // <deviceId>-mqtt
static char s_topic_status[64];                // <topic>/status (availability, retained)
static char s_topic_state[64];                 // <topic>/state
static char s_topic_cmd[64];                   // <topic>/cmd/+
static char s_topic_update[64];                // <topic>/update (JSON for the HA update entity)

static void publish_state(void);
static void publish_update(bool force);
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

int mqtt_zb_publish(const char *topic, const char *data, int len, int qos, int retain)
{
    esp_mqtt_client_handle_t c = s_client;
    if (c == NULL || !vars.mqttConn || s_suspended)
        return -1;
    int id = esp_mqtt_client_publish(c, topic, data, len, qos, retain);
    if (id >= 0)
        s_pub_count++;
    return id;
}

#if CONFIG_XZG_ZIGBEE
int mqtt_zb_publish_gen(const char *topic, size_t len, int retain, zb_mqtt_gen_fn gen, void *ctx)
{
    esp_mqtt_client_handle_t c = s_client;
    if (c == NULL || !vars.mqttConn || s_suspended)
        return -1;
    int id = mqtt_stream_publish(c, topic, len, retain, gen, ctx);
    if (id >= 0)
        s_pub_count++;
    return id;
}
#endif

static void publish_discovery(esp_mqtt_client_handle_t c);
static void publish_homed_discovery(esp_mqtt_client_handle_t c);
void mqtt_discovery_apply(void)
{
    esp_mqtt_client_handle_t c = s_client;
    if (c == NULL || !vars.mqttConn)
        return; // not connected: the connect handler announces
    if (mqttCfg.discovery && !s_discovery_sent)
    {
        esp_mqtt_client_subscribe(c, s_topic_hastatus, 0); // HA birth message (also subscribed on every connect)
        publish_discovery(c);
        s_discovery_sent = true;
    }
    if (mqttCfg.homed && !s_homed_sent)
    {
        publish_homed_discovery(c);
        s_homed_sent = true;
    }
}

int mqtt_zb_subscribe(const char *topic, int qos)
{
    esp_mqtt_client_handle_t c = s_client;
    return (c == NULL || !vars.mqttConn) ? -1 : esp_mqtt_client_subscribe(c, topic, qos);
}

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

typedef enum { CMD_RST, CMD_BSL, CMD_REJOIN, CMD_RESTART, CMD_NIGHT, CMD_LEDPWR, CMD_LEDUSB, CMD_UPDATE, CMD_UPDCHECK, CMD_AUTOMATION } cmd_t;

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
    {"button", "updcheck", "Check for updates", NULL, "updcheck", NULL, NULL, "config", "mdi:update"},
    {"switch", "night", "Night mode", "night", "night", NULL, NULL, "config", "mdi:weather-night"},
    {"switch", "ledpwr", "Power LED off", "ledPwr", "ledpwr", NULL, NULL, "config", "mdi:led-off"},
    {"switch", "ledusb", "USB LED off", "ledUsb", "ledusb", NULL, NULL, "config", "mdi:led-off"},
};
#define N_ENTS (sizeof(s_ents) / sizeof(s_ents[0]))

static const char *const s_cmds[] = {[CMD_RST] = "rst", [CMD_BSL] = "bsl", [CMD_REJOIN] = "rejoin", [CMD_RESTART] = "restart",
                                     [CMD_NIGHT] = "night", [CMD_LEDPWR] = "ledpwr", [CMD_LEDUSB] = "ledusb",
                                     [CMD_UPDATE] = "update", [CMD_UPDCHECK] = "updcheck", [CMD_AUTOMATION] = "automation"};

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
    char url[64], h6[48];
    const char *ip = ip_now();
    if (strcmp(ip, "0.0.0.0") == 0 && net6_netif_best_addr(vars.connectedEther ? eth_get_netif() : esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), h6, sizeof(h6)))
        snprintf(url, sizeof(url), "http://[%s]", h6); // IPv6-only network
    else
        snprintf(url, sizeof(url), "http://%s", ip);
    cJSON_AddStringToObject(d, "cu", url);
    return d;
}

char *mqtt_ha_device_json(void)
{
    cJSON *d = device_block();
    char *s = cJSON_PrintUnformatted(d);
    cJSON_Delete(d);
    return s;
}

static void publish_discovery(esp_mqtt_client_handle_t c)
{
    char topic[MAX_DEV_ID_LONG + 100], buf[80];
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

    // HA update entity: everything comes from the JSON on <topic>/update, install = payload INSTALL
    cJSON *o = cJSON_CreateObject();
    if (o == NULL)
    {
        return;
    }
    snprintf(buf, sizeof(buf), "%s-fw", systemCfg.deviceId);
    cJSON_AddStringToObject(o, "name", "Firmware update");
    cJSON_AddStringToObject(o, "uniq_id", buf);
    cJSON_AddStringToObject(o, "avty_t", s_topic_status);
    cJSON_AddStringToObject(o, "dev_cla", "firmware");
    cJSON_AddStringToObject(o, "stat_t", s_topic_update);
    snprintf(buf, sizeof(buf), "%s/cmd/update", mqttCfg.topic);
    cJSON_AddStringToObject(o, "cmd_t", buf);
    cJSON_AddStringToObject(o, "pl_inst", "INSTALL");
    cJSON_AddItemToObject(o, "dev", device_block());
    snprintf(topic, sizeof(topic), "%s/update/%s/fw/config", mqttCfg.haPrefix, systemCfg.deviceId);
    publish_json(c, topic, o, 1);
    cJSON_Delete(o);
}

// Arduino firmware (<= 20241001) published retained HA configs as homeassistant/<comp>/<mqtt topic>/<id>/config with
// state on <topic>/state, which now carries other keys: HA then logs template warnings (wlanSsid, lanIp, zbhw, ...).
// Clear them once per boot (also with discovery off); never touch a topic this firmware publishes itself.
static bool s_legacy_cleared;
static void clear_legacy_discovery(esp_mqtt_client_handle_t c)
{
    static const char *const ids[] = {"button/rst_esp", "button/rst_zig", "button/enbl_bsl", "binary_sensor/socket", "sensor/uptime",
                                      "sensor/wlanIp", "sensor/wlanSsid", "sensor/wlanRssi", "sensor/lanIp", "sensor/temperature",
                                      "sensor/temperature1w", "sensor/hostname", "sensor/connections", "sensor/mode", "sensor/zbhw",
                                      "sensor/zbrl", "sensor/zbfw", "update/upd_esp", "update/upd_zb"};
    const char *pfx[] = {"homeassistant", mqttCfg.haPrefix};
    char topic[MAX_DEV_ID_LONG + 160], cur[MAX_DEV_ID_LONG + 160];
    if (s_legacy_cleared || !mqttCfg.topic[0])
    {
        return;
    }
    for (size_t p = 0; p < 2; p++)
    {
        if (p == 1 && (!pfx[1][0] || strcmp(pfx[0], pfx[1]) == 0))
        {
            break;
        }
        for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        {
            const char *id = strchr(ids[i], '/') + 1;
            snprintf(topic, sizeof(topic), "%s/%.*s/%s/%s/config", pfx[p], (int)(id - ids[i] - 1), ids[i], mqttCfg.topic, id);
            bool ours = false;
            for (size_t k = 0; k < N_ENTS && !ours; k++)
            {
                snprintf(cur, sizeof(cur), "%s/%s/%s/%s/config", mqttCfg.haPrefix, s_ents[k].comp, systemCfg.deviceId, s_ents[k].id);
                ours = strcmp(cur, topic) == 0;
            }
            if (!ours)
            {
                esp_mqtt_client_enqueue(c, topic, "", 0, 1, 1, true);
            }
        }
    }
    s_legacy_cleared = true;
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
    if (cmd == CMD_UPDATE && !(event->data_len == 7 && strncasecmp(event->data, "INSTALL", 7) == 0))
    {
        ESP_LOGW(TAG, "update: payload must be INSTALL");
        return;
    }
    switch (cmd)
    {
    case CMD_RST:
    case CMD_BSL:
    case CMD_REJOIN:
    {
        zb_seq_t seq = cmd == CMD_RST ? ZB_SEQ_RESET : cmd == CMD_BSL ? ZB_SEQ_BSL : ZB_SEQ_REJOIN;
        if (!zb_ctl_has_seq(0, seq) || zb_ctl_is_busy(0))
        {
            ESP_LOGW(TAG, "refused: no sequence or busy");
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
    case CMD_UPDCHECK:
        fwu_check();
        break;
    case CMD_UPDATE:
    {
        const char *why = "";
        if (!fwu_install(&why))
        {
            ESP_LOGW(TAG, "update refused: %s", why);
        }
        break;
    }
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
    case CMD_AUTOMATION: // ON/OFF switches the automations engine (lat/lon kept)
    {
#if CONFIG_XZG_AUTOMATION
        float lat, lon;
        au_glue_latlon(&lat, &lon);
        if (au_glue_cfg(payload_on(event), lat, lon) != 0)
        {
            ESP_LOGW(TAG, "automation: cfg failed");
        }
#endif
        break;
    }
    default:
        ESP_LOGD(TAG, "ignored topic %.*s", event->topic_len, event->topic);
    }
}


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
        mqtt_discovery_apply(); // HA/HOMEd configs of the gateway: retained, once per boot
        clear_legacy_discovery(client);
        publish_update(true);
#if CONFIG_XZG_ZIGBEE
        zigbee_mqtt_connected(); // T/zigbee/... (xzg_zigbee_coordinator)
#endif
#if CONFIG_XZG_IR
        ir_glue_mqtt_connected(); // T/ir/... (xzg_ir_component)
#endif
        ble_glue_mqtt_connected(); // T/ble/... (xzg_ble_component)
#if CONFIG_XZG_AUTOMATION
        mqtt_au_resubscribe(); // topics of mqtt triggers
        mqtt_au_state();
        au_post_sys(AU_K_MQTT_UP, NULL);
#endif
        break;
    case MQTT_EVENT_DISCONNECTED:
        vars.mqttConn = false;
        ESP_LOGI(TAG, "disconnected");
        if (s_force_rc)
        {
            // mqtt_reconnect_now(): the client is now in WAIT_RECONNECT; skip reconnect_timeout_ms
            s_force_rc = false;
            esp_mqtt_client_reconnect(s_client);
        }
#if CONFIG_XZG_IR
        ir_glue_mqtt_disconnected();
#endif
#if CONFIG_XZG_AUTOMATION
        au_post_sys(AU_K_MQTT_DOWN, NULL);
#endif
        break;
    case MQTT_EVENT_DATA:
        s_rx_count++;
#if CONFIG_XZG_IR
        if (ir_glue_mqtt_data(event)) // first: only IR messages may be longer than the client buffer
            break;
#endif
#if CONFIG_XZG_AUTOMATION
        if (event->current_data_offset == 0 && event->topic_len > 0) // first chunk only; every topic (zigbee too), before the handlers
        {
            au_glue_mqtt_rx(event->topic, event->topic_len, event->data, event->data_len);
        }
#endif
        if (topic_is(event, s_topic_hastatus))
        {
            if (event->data_len == 6 && strncmp(event->data, "online", 6) == 0 && mqttCfg.discovery)
            {
                publish_discovery(client); // HA restarted: re-announce
#if CONFIG_XZG_IR
                ir_glue_ha_birth();
#endif
                ble_glue_ha_birth();
            }
        }
#if CONFIG_XZG_ZIGBEE
        else if (zigbee_mqtt_data(event->topic, event->topic_len, event->data, event->data_len))
        {
        }
#endif
        else
        {
            handle_cmd(event);
        }
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "error %d", event->error_handle ? event->error_handle->error_type : -1);
        break;
    default:
        break;
    }
}

// {"temp","cpu","heap"(free kB),"uptime"(s),"clients","ip","link","rssi"(null without wifi),"ver","radio","night","ledPwr","ledUsb","reconn"}
/* ---------------------------------------------------------------- automations (automation_api.h, called by automation_glue) */

bool mqtt_au_connected(void) { return s_client != NULL && vars.mqttConn && !s_suspended; }

// true when topic is <base>/cmd or under <base>/cmd/ (our own command space: loop/abuse guard)
static bool au_topic_forbidden(const char *topic)
{
    size_t bl = strlen(mqttCfg.topic);
    return bl && strncmp(topic, mqttCfg.topic, bl) == 0 && strncmp(topic + bl, "/cmd", 4) == 0 && (topic[bl + 4] == 0 || topic[bl + 4] == '/');
}

int mqtt_au_publish(const char *topic, const char *payload, int qos, bool retain)
{
    if (!topic || !*topic || !mqtt_au_connected() || au_topic_forbidden(topic))
    {
        return -1;
    }
    int id = esp_mqtt_client_enqueue(s_client, topic, payload ? payload : "", 0, qos, retain, true);
    if (id >= 0)
    {
        s_pub_count++;
    }
    return id;
}

static volatile bool s_au_resub;

void mqtt_au_resubscribe(void)
{
#if CONFIG_XZG_AUTOMATION
    s_au_resub = true; // done by mqtt_periodic_task: subscribe blocks on the socket, callers may be the auto task
    if (s_pub_task != NULL)
    {
        xTaskNotifyGive(s_pub_task);
    }
#endif
}

static void au_resub_now(void)
{
#if CONFIG_XZG_AUTOMATION
    if (!s_au_resub || !mqtt_au_connected())
    {
        return; // the connect handler asks again
    }
    s_au_resub = false;
    int n = 0;
    char *b = au_glue_mqtt_topics(&n), *p = b;
    for (int i = 0; b && i < n; i++, p += strlen(p) + 1)
    {
        if (*p)
        {
            esp_mqtt_client_subscribe(s_client, p, 0);
        }
    }
    free(b);
#endif
}

void mqtt_au_state(void)
{
#if CONFIG_XZG_AUTOMATION
    if (!mqtt_au_connected())
    {
        return;
    }
    au_state_t st;
    au_glue_state(&st);
    char topic[80], b[64];
    snprintf(topic, sizeof(topic), "%s/automation", mqttCfg.topic);
    snprintf(b, sizeof(b), "{\"on\":%s,\"safe\":%s,\"drops\":%lu}", st.on ? "true" : "false", st.safe ? "true" : "false", (unsigned long)st.drops);
    if (esp_mqtt_client_enqueue(s_client, topic, b, 0, 0, 1, true) >= 0)
    {
        s_pub_count++;
    }
#endif
}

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
    cJSON_AddNumberToObject(o, "heap", heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024);
    cJSON_AddNumberToObject(o, "uptime", (int)(esp_timer_get_time() / 1000000LL));
    cJSON_AddNumberToObject(o, "clients", uarts_clients());
    cJSON_AddStringToObject(o, "ip", ip_now());
    {
        char h6[48];
        if (net6_netif_best_addr(vars.connectedEther ? eth_get_netif() : esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), h6, sizeof(h6)))
            cJSON_AddStringToObject(o, "ip6", h6);
    }
    cJSON_AddStringToObject(o, "link", vars.connectedEther ? "eth" : "wifi");
    int rssi = wifi_get_rssi(); // 0 = no Wi-Fi; the key must always be there: HA warns about a missing one and keeps the old value
    cJSON_AddItemToObject(o, "rssi", rssi ? cJSON_CreateNumber(rssi) : cJSON_CreateNull());
    cJSON_AddStringToObject(o, "ver", VERSION);
    cJSON *r = radio_info_json(0, RADIO_OP_CACHED);
    const cJSON *rv = r ? cJSON_GetObjectItem(r, "valid") : NULL;
    const cJSON *rf = r ? cJSON_GetObjectItem(r, "fw") : NULL;
    const cJSON *rt = r ? cJSON_GetObjectItem(r, "type") : NULL;
    if (cJSON_IsTrue(rv) && cJSON_IsString(rf) && rf->valuestring[0])
    {
        char rb[64];
        const char *ty = cJSON_IsString(rt) ? rt->valuestring : "";
        snprintf(rb, sizeof(rb), "%s%s%s", ty, ty[0] ? " " : "", rf->valuestring);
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
    publish_update(true);
}

// <topic>/update for the HA update entity. Called from the updater task (listener) and from MQTT/periodic
// context. Progress-only changes go out at most once a second; any other change at once.
static void publish_update(bool force)
{
    static fwu_state_t last_state = FWU_IDLE;
    static bool last_avail;
    static int last_pct = -1;
    static int64_t last_ms;
    esp_mqtt_client_handle_t c = s_client;
    if (c == NULL || !vars.mqttConn || s_suspended)
    {
        return;
    }
    fwu_status_t st;
    fwu_status(&st);
    bool dl = st.state == FWU_DOWNLOADING_FW || st.state == FWU_DOWNLOADING_FS;
    int pct = dl ? st.progress : -1;
    int64_t now = esp_timer_get_time() / 1000;
    if (!force)
    {
        bool same = st.state == last_state && st.available == last_avail;
        if (same && (pct == last_pct || now - last_ms < 1000))
        {
            return;
        }
    }
    last_state = st.state;
    last_avail = st.available;
    last_pct = pct;
    last_ms = now;

    cJSON *o = cJSON_CreateObject();
    if (o == NULL)
    {
        return;
    }
    cJSON_AddStringToObject(o, "installed_version", VERSION);
    cJSON_AddStringToObject(o, "latest_version", st.available && st.latest[0] ? st.latest : VERSION);
    cJSON_AddStringToObject(o, "title", "XZG firmware");
    cJSON_AddStringToObject(o, "release_summary", st.notes);
    if (st.url[0]) // HA drops the whole message when release_url is not a valid URL
    {
        cJSON_AddStringToObject(o, "release_url", st.url);
    }
    cJSON_AddBoolToObject(o, "in_progress", dl || st.state == FWU_REBOOTING);
    if (dl)
    {
        cJSON_AddNumberToObject(o, "update_percentage", pct);
    }
    else
    {
        cJSON_AddNullToObject(o, "update_percentage");
    }
    publish_json(c, s_topic_update, o, 0);
    cJSON_Delete(o);
}

static void update_listener(void) { publish_update(false); }

static void mqtt_periodic_task(void *arg)
{
    (void)arg;
    TickType_t next = xTaskGetTickCount() + pdMS_TO_TICKS(MAX(mqttCfg.updateInt, 1) * 1000);
    while (true)
    {
        const TickType_t now = xTaskGetTickCount();
        ulTaskNotifyTake(pdTRUE, mqttCfg.updateInt == 0 ? portMAX_DELAY : (int32_t)(next - now) > 0 ? next - now : 0); // woken early by mqtt_au_resubscribe()
        if (s_client != NULL && !s_suspended)
        {
            au_resub_now();
        }
        if (mqttCfg.updateInt == 0 || (int32_t)(xTaskGetTickCount() - next) < 0)
        {
            continue;
        }
        next = xTaskGetTickCount() + pdMS_TO_TICKS(MAX(mqttCfg.updateInt, 1) * 1000);
        if (s_client == NULL || s_suspended)
        {
            continue; // flash mode: skip the cycle
        }
        publish_state();
    }
}

// HOMEd Custom: one command registers (or refreshes) this device in its database with every
// binding in place. Idempotent: updateDevice matches the device by name and adds it when new.
// Expose types/options follow homed-common expose.json: generic names get "type" via options,
// labels go to "title"; bindings are keyed by property name (= expose name for generic types).
static const struct
{
    const char *name; // expose / property name
    const char *fld;  // state JSON field read back (NULL: write-only button)
    const char *cmd;  // <topic>/cmd/<cmd> written on control (NULL: read-only)
    const char *opt;  // options JSON (NULL: defaults from expose.json)
} s_homed[] = {
    {"temperature", "temp", NULL, "{\"title\":\"Chip temperature\",\"diagnostic\":true}"},
    {"cpuLoad", "cpu", NULL, "{\"type\":\"sensor\",\"title\":\"CPU load\",\"unit\":\"%\",\"state\":\"measurement\",\"icon\":\"mdi:cpu-32-bit\",\"diagnostic\":true}"},
    {"freeHeap", "heap", NULL, "{\"type\":\"sensor\",\"title\":\"Free heap\",\"unit\":\"kB\",\"class\":\"data_size\",\"state\":\"measurement\",\"icon\":\"mdi:memory\",\"diagnostic\":true}"},
    {"uptime", "uptime", NULL, "{\"type\":\"sensor\",\"title\":\"Uptime\",\"unit\":\"s\",\"class\":\"duration\",\"icon\":\"mdi:timer-outline\",\"diagnostic\":true}"},
    {"clients", "clients", NULL, "{\"type\":\"sensor\",\"title\":\"Socket clients\",\"state\":\"measurement\",\"icon\":\"mdi:lan-connect\"}"},
    {"rssi", "rssi", NULL, "{\"type\":\"sensor\",\"title\":\"Wi-Fi RSSI\",\"unit\":\"dBm\",\"class\":\"signal_strength\",\"state\":\"measurement\",\"diagnostic\":true}"},
    {"ipAddress", "ip", NULL, "{\"type\":\"sensor\",\"title\":\"IP address\",\"icon\":\"mdi:ip-network\",\"diagnostic\":true}"},
    {"connection", "link", NULL, "{\"type\":\"sensor\",\"title\":\"Connection\",\"icon\":\"mdi:lan\",\"diagnostic\":true}"},
    {"firmware", "ver", NULL, "{\"type\":\"sensor\",\"title\":\"Firmware\",\"icon\":\"mdi:chip\",\"diagnostic\":true}"},
    {"radioFirmware", "radio", NULL, "{\"type\":\"sensor\",\"title\":\"Radio firmware\",\"icon\":\"mdi:zigbee\",\"diagnostic\":true}"},
    {"reconnects", "reconn", NULL, "{\"type\":\"sensor\",\"title\":\"MQTT reconnects\",\"icon\":\"mdi:counter\",\"diagnostic\":true}"},
    {"nightActive", "nightOn", NULL, "{\"type\":\"binary\",\"title\":\"Night mode active\",\"icon\":\"mdi:weather-night\"}"},
    {"nightMode", "night", "night", "{\"type\":\"toggle\",\"title\":\"Night mode\",\"icon\":\"mdi:weather-night\",\"control\":true}"},
    {"powerLedOff", "ledPwr", "ledpwr", "{\"type\":\"toggle\",\"title\":\"Power LED off\",\"icon\":\"mdi:led-off\"}"},
    {"usbLedOff", "ledUsb", "ledusb", "{\"type\":\"toggle\",\"title\":\"USB LED off\",\"icon\":\"mdi:led-off\"}"},
    {"restart", NULL, "restart", "{\"type\":\"button\",\"title\":\"Restart ESP\",\"icon\":\"mdi:restart\"}"},
    {"radioReset", NULL, "rst", "{\"type\":\"button\",\"title\":\"Restart radio\",\"icon\":\"mdi:restart\"}"},
    {"radioBootloader", NULL, "bsl", "{\"type\":\"button\",\"title\":\"Radio bootloader\",\"icon\":\"mdi:download\"}"},
    {"routerRejoin", NULL, "rejoin", "{\"type\":\"button\",\"title\":\"Router rejoin\",\"icon\":\"mdi:link-variant\"}"},
};

static void publish_homed_discovery(esp_mqtt_client_handle_t c)
{
    char id[40], buf[64];
    size_t n = 0;
    for (const char *p = systemCfg.deviceId; *p && n < sizeof(id) - 1; p++, n++)
    {
        id[n] = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : '_';
    }
    id[n] = 0;

    cJSON *root = cJSON_CreateObject();
    cJSON *d = cJSON_AddObjectToObject(root, "data");
    cJSON *ex = cJSON_AddArrayToObject(d, "exposes");
    cJSON *opt = cJSON_AddObjectToObject(d, "options");
    cJSON *bindings = cJSON_AddObjectToObject(d, "bindings");
    for (size_t i = 0; i < sizeof(s_homed) / sizeof(s_homed[0]); i++)
    {
        cJSON_AddItemToArray(ex, cJSON_CreateString(s_homed[i].name));
        if (s_homed[i].opt)
        {
            cJSON_AddItemToObject(opt, s_homed[i].name, cJSON_Parse(s_homed[i].opt));
        }
        cJSON *b = cJSON_AddObjectToObject(bindings, s_homed[i].name);
        if (s_homed[i].fld)
        {
            snprintf(buf, sizeof(buf), "{{ json.%s }}", s_homed[i].fld);
            cJSON_AddStringToObject(b, "inTopic", s_topic_state);
            cJSON_AddStringToObject(b, "inPattern", buf);
        }
        if (s_homed[i].cmd)
        {
            snprintf(buf, sizeof(buf), "%s/cmd/%s", mqttCfg.topic, s_homed[i].cmd);
            cJSON_AddStringToObject(b, "outTopic", buf); // payload: true/false (toggle) or true (button)
        }
    }
    cJSON_AddStringToObject(d, "id", id);
    cJSON_AddStringToObject(d, "name", systemCfg.deviceId);
    snprintf(buf, sizeof(buf), "XZG Zigbee gateway %s", VERSION);
    cJSON_AddStringToObject(d, "note", buf);
    cJSON_AddBoolToObject(d, "real", true);
    cJSON_AddStringToObject(d, "availabilityTopic", s_topic_status); // LWT payload is online/offline: no pattern needed
    cJSON_AddStringToObject(root, "action", "updateDevice");
    cJSON_AddStringToObject(root, "device", systemCfg.deviceId);

    char *js = cJSON_PrintUnformatted(root);
    if (js)
    {
        snprintf(buf, sizeof(buf), "%s/command/custom", mqttCfg.homedPrefix);
        suspendable_publish(c, buf, js, 0, 0); // a command: not retained
        free(js);
    }
    cJSON_Delete(root);
}
// Got an IP while disconnected (MQTT starts before the link is up): connect now instead of waiting
// for reconnect_timeout_ms. Commands published meanwhile (QoS 0, not retained) would be lost.
static void mqtt_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    if (s_client && !vars.mqttConn)
        esp_mqtt_client_reconnect(s_client);
}

int mqtt_reconnect_now(void)
{
    if (!s_client)
        return -1;
    // Disconnect is asynchronous (the MQTT task handles DISCONNECT_BIT), so reconnect cannot be
    // requested here: the state is still CONNECTED and esp_mqtt_client_reconnect() would return
    // ESP_FAIL although the connection does drop. Ask the DISCONNECTED handler to reconnect at once.
    if (vars.mqttConn)
    {
        s_force_rc = true;
        return esp_mqtt_client_disconnect(s_client) == ESP_OK ? 0 : (s_force_rc = false, -1);
    }
    // Not connected: hurry a client that waits for its reconnect timer, but report failure,
    // because nothing was reconnected (the caller must not count it).
    esp_mqtt_client_reconnect(s_client);
    return -1;
}

void mqtt_start(void)
{
    if (!mqttCfg.enable)
    {
        ESP_LOGI(TAG, "disabled in config");
        return;
    }

    {
        char hp[80];
        ipu_hostport(hp, sizeof(hp), mqttCfg.server, mqttCfg.port); // "[2001:db8::5]:1883" for an IPv6 literal
        snprintf(s_uri, sizeof(s_uri), "mqtt://%s", hp);
    }
    snprintf(s_client_id, sizeof(s_client_id), "%s-mqtt", systemCfg.deviceId);
    snprintf(s_topic_status, sizeof(s_topic_status), "%s/status", mqttCfg.topic);
    snprintf(s_topic_state, sizeof(s_topic_state), "%s/state", mqttCfg.topic);
    snprintf(s_topic_update, sizeof(s_topic_update), "%s/update", mqttCfg.topic);
    fwu_set_listener(update_listener);

    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s/cmd/+", mqttCfg.topic);
    snprintf(s_topic_hastatus, sizeof(s_topic_hastatus), "%s/status", mqttCfg.haPrefix);

    if (s_client != NULL)
    {
        ESP_LOGI(TAG, "restarting: config changed");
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

#if CONFIG_XZG_ZIGBEE
    cfg.network.transport = mqtt_stream_transport(); // plain TCP that can also send generated payloads
    if (cfg.network.transport == NULL)
    {
        ESP_LOGE(TAG, "no memory for the transport");
        return;
    }
#endif
    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL)
    {
        ESP_LOGE(TAG, "client init failed");
        return;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_client);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, mqtt_got_ip, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, mqtt_got_ip, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_GOT_IP6, mqtt_got_ip, NULL); // IPv6-only networks
    ESP_LOGI(TAG, "started, broker %s, client id %s", s_uri, s_client_id);

    if (s_pub_task != NULL)
    {
        vTaskDelete(s_pub_task);
        s_pub_task = NULL;
    }
    if (mqttCfg.updateInt > 0 || MQTT_AU_ON) // automations: the task also does the trigger subscriptions
    {
        if (xTaskCreate(mqtt_periodic_task, "mqtt_pub", 3072, NULL, 4, &s_pub_task) != pdPASS)
        {
            ESP_LOGE(TAG, "periodic task create failed");
            s_pub_task = NULL;
        }
    }
}
