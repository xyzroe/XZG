#include "mqtt.h"
#include "config.h"
#include "chip.h"
#include "uarts.h"
#include "zb_ctl.h"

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
static char s_cmd_rst[64], s_cmd_bsl[64], s_cmd_rejoin[64];

static bool s_discovery_sent, s_homed_sent; // HA discovery: retained, once per boot is enough
static char s_disc_temp[MAX_DEV_ID_LONG + 40]; // homeassistant/sensor/<deviceId>/temp/config
static char s_disc_heap[MAX_DEV_ID_LONG + 40]; // homeassistant/sensor/<deviceId>/heap/config
static char s_uniq_temp[64], s_uniq_heap[64];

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

// HA discovery skeleton: temperature and heap sensors fed from the <topic>/state JSON
static void publish_discovery(esp_mqtt_client_handle_t c)
{
    cJSON *o = cJSON_CreateObject();
    if (o)
    {
        cJSON_AddStringToObject(o, "name", "Temperature");
        cJSON_AddStringToObject(o, "stat_t", s_topic_state);
        cJSON_AddStringToObject(o, "val_tpl", "{{ value_json.temp }}");
        cJSON_AddStringToObject(o, "avty_t", s_topic_status);
        cJSON_AddStringToObject(o, "uniq_id", s_uniq_temp);
        cJSON_AddStringToObject(o, "dev_cla", "temperature");
        cJSON_AddStringToObject(o, "unit_of_meas", "\u00b0C");
        publish_json(c, s_disc_temp, o, 1);
        cJSON_Delete(o);
    }

    o = cJSON_CreateObject();
    if (o)
    {
        cJSON_AddStringToObject(o, "name", "Heap used");
        cJSON_AddStringToObject(o, "stat_t", s_topic_state);
        cJSON_AddStringToObject(o, "val_tpl", "{{ value_json.heap }}");
        cJSON_AddStringToObject(o, "avty_t", s_topic_status);
        cJSON_AddStringToObject(o, "uniq_id", s_uniq_heap);
        cJSON_AddStringToObject(o, "unit_of_meas", "kB");
        publish_json(c, s_disc_heap, o, 1);
        cJSON_Delete(o);
    }
}

// <topic>/cmd/rst -> reset, /cmd/bsl -> bootloader, /cmd/rejoin -> router rejoin; rest ignored
static void handle_cmd(const esp_mqtt_event_handle_t event)
{
    if (s_suspended)
    {
        ESP_LOGD(TAG, "cmd ignored, flash mode");
        return;
    }
    if (topic_is(event, s_cmd_rst))
    {
        ESP_LOGI(TAG, "cmd: reset");
        zb_reset();
    }
    else if (topic_is(event, s_cmd_bsl))
    {
        ESP_LOGI(TAG, "cmd: bsl");
        zb_enter_bsl();
    }
    else if (topic_is(event, s_cmd_rejoin))
    {
        ESP_LOGI(TAG, "cmd: rejoin");
        zb_router_rejoin();
    }
    else
    {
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
        esp_mqtt_client_subscribe(client, s_topic_cmd, 0);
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
        handle_cmd(event);
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "error type %d", event->error_handle ? event->error_handle->error_type : -1);
        break;
    default:
        ESP_LOGD(TAG, "event %d", event_id);
        break;
    }
}

// {"temp":<dev temp or null>,"heap":<free kB>,"uptime":<s>,"clients":<n>}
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
    cJSON_AddNumberToObject(o, "heap", esp_get_free_heap_size() / 1024);
    cJSON_AddNumberToObject(o, "uptime", (int)(esp_timer_get_time() / 1000000LL));
    cJSON_AddNumberToObject(o, "clients", uarts_clients());

    char *s = cJSON_PrintUnformatted(o);
    if (s)
    {
        suspendable_publish(s_client, s_topic_state, s, 0, 0);
        free(s);
    }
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
    } sw[] = {{"switch", "rst", "Restart radio"}, {"switch_1", "bsl", "Enter bootloader"}, {"switch_2", "rejoin", "Router rejoin"}};
    for (size_t i = 0; i < sizeof(sw) / sizeof(sw[0]); i++)
    {
        snprintf(topic_cmd, sizeof(topic_cmd), "%s/cmd/%s", mqttCfg.topic, sw[i].cmd);
        cJSON *o = cJSON_AddObjectToObject(bindings, sw[i].prop);
        cJSON_AddStringToObject(o, "outTopic", topic_cmd);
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
    snprintf(s_cmd_rst, sizeof(s_cmd_rst), "%s/cmd/rst", mqttCfg.topic);
    snprintf(s_cmd_bsl, sizeof(s_cmd_bsl), "%s/cmd/bsl", mqttCfg.topic);
    snprintf(s_cmd_rejoin, sizeof(s_cmd_rejoin), "%s/cmd/rejoin", mqttCfg.topic);
    strlcpy(s_disc_temp, mqttCfg.haPrefix, sizeof(s_disc_temp));
    strlcat(s_disc_temp, "/sensor/", sizeof(s_disc_temp));
    strlcat(s_disc_temp, systemCfg.deviceId, sizeof(s_disc_temp));
    strlcat(s_disc_temp, "/temp/config", sizeof(s_disc_temp));
    strlcpy(s_disc_heap, mqttCfg.haPrefix, sizeof(s_disc_heap));
    strlcat(s_disc_heap, "/sensor/", sizeof(s_disc_heap));
    strlcat(s_disc_heap, systemCfg.deviceId, sizeof(s_disc_heap));
    strlcat(s_disc_heap, "/heap/config", sizeof(s_disc_heap));
    snprintf(s_uniq_temp, sizeof(s_uniq_temp), "%s-temp", systemCfg.deviceId);
    snprintf(s_uniq_heap, sizeof(s_uniq_heap), "%s-heap", systemCfg.deviceId);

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
