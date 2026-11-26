#include "mqtt.h"
#include "config.h"
#include "chip.h"
#include "uarts.h"
#include "zb_ctl.h"

#define TAG "mqtt"

extern SysVarsStruct vars;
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
static char s_st_temp[64], s_st_heap[64], s_st_uptime[64], s_st_clients[64]; // <topic>/state/<prop>
static bool s_discovery_sent, s_homed_sent; // HA discovery: retained, once per boot is enough
static char s_topic_expose[64];                // <topic>/expose (HOMEd, retained)
static char s_disc_temp[MAX_DEV_ID_LONG + 40]; // homeassistant/sensor/<deviceId>/temp/config
static char s_disc_heap[MAX_DEV_ID_LONG + 40]; // homeassistant/sensor/<deviceId>/heap/config
static char s_uniq_temp[64], s_uniq_heap[64];

void mqtt_suspend(bool on) { s_suspended = on; }

// All publishes go through here: while suspended (flash mode) they are dropped.
static int suspendable_publish(esp_mqtt_client_handle_t c, const char *topic, const char *data, int qos, int retain)
{
    if (s_suspended)
    {
        return -1;
    }
    return esp_mqtt_client_publish(c, topic, data, 0, qos, retain);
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
            // HOMEd custom: capabilities skeleton for the device database entry
            char *js = NULL;
            cJSON *e = cJSON_CreateObject();
            if (e)
            {
                cJSON_AddStringToObject(e, "name", vars.deviceId);
                cJSON_AddStringToObject(e, "model", "XZG");
                cJSON_AddStringToObject(e, "status", "online");
                cJSON *ex = cJSON_AddArrayToObject(e, "exposes");
                cJSON_AddItemToArray(ex, cJSON_CreateString("temperature"));
                cJSON_AddItemToArray(ex, cJSON_CreateString("heap"));
                cJSON_AddItemToArray(ex, cJSON_CreateString("uptime"));
                cJSON_AddItemToArray(ex, cJSON_CreateString("clients"));
                js = cJSON_PrintUnformatted(e);
                cJSON_Delete(e);
            }
            if (js)
            {
                suspendable_publish(client, s_topic_expose, js, 0, 1);
                free(js);
            }
            s_homed_sent = true;
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        vars.mqttConn = false;
        ESP_LOGI(TAG, "disconnected");
        break;
    case MQTT_EVENT_DATA:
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
    // plain per-property topics: the surface for Homed custom bindings
    char v[16];
    if (chip_temperature(&chip_c))
    {
        snprintf(v, sizeof(v), "%.1f", chip_c + (int8_t)hwConfig.tempOffset);
        suspendable_publish(s_client, s_st_temp, v, 0, 0);
    }
    snprintf(v, sizeof(v), "%d", (int)(esp_get_free_heap_size() / 1024));
    suspendable_publish(s_client, s_st_heap, v, 0, 0);
    snprintf(v, sizeof(v), "%d", (int)(esp_timer_get_time() / 1000000LL));
    suspendable_publish(s_client, s_st_uptime, v, 0, 0);
    snprintf(v, sizeof(v), "%d", uarts_clients());
    suspendable_publish(s_client, s_st_clients, v, 0, 0);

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

void mqtt_start(void)
{
    if (!mqttCfg.enable)
    {
        ESP_LOGI(TAG, "disabled in config");
        return;
    }

    snprintf(s_uri, sizeof(s_uri), "mqtt://%s:%d", mqttCfg.server, mqttCfg.port);
    snprintf(s_client_id, sizeof(s_client_id), "%s-mqtt", vars.deviceId);
    snprintf(s_topic_status, sizeof(s_topic_status), "%s/status", mqttCfg.topic);
    snprintf(s_topic_expose, sizeof(s_topic_expose), "%s/expose", mqttCfg.topic);
    snprintf(s_topic_state, sizeof(s_topic_state), "%s/state", mqttCfg.topic);
    snprintf(s_st_temp, sizeof(s_st_temp), "%s/state/temp", mqttCfg.topic);
    snprintf(s_st_heap, sizeof(s_st_heap), "%s/state/heap", mqttCfg.topic);
    snprintf(s_st_uptime, sizeof(s_st_uptime), "%s/state/uptime", mqttCfg.topic);
    snprintf(s_st_clients, sizeof(s_st_clients), "%s/state/clients", mqttCfg.topic);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s/cmd/+", mqttCfg.topic);
    snprintf(s_cmd_rst, sizeof(s_cmd_rst), "%s/cmd/rst", mqttCfg.topic);
    snprintf(s_cmd_bsl, sizeof(s_cmd_bsl), "%s/cmd/bsl", mqttCfg.topic);
    snprintf(s_cmd_rejoin, sizeof(s_cmd_rejoin), "%s/cmd/rejoin", mqttCfg.topic);
    snprintf(s_disc_temp, sizeof(s_disc_temp), "homeassistant/sensor/%s/temp/config", vars.deviceId);
    snprintf(s_disc_heap, sizeof(s_disc_heap), "homeassistant/sensor/%s/heap/config", vars.deviceId);
    snprintf(s_uniq_temp, sizeof(s_uniq_temp), "%s-temp", vars.deviceId);
    snprintf(s_uniq_heap, sizeof(s_uniq_heap), "%s-heap", vars.deviceId);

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
