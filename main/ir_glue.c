#include "ir_glue.h"
#if CONFIG_XZG_IR
#include <math.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "access.h"
#include "config.h"
#include "events.h"
#include "ir_http.h"
#include "ir_mqtt.h"
#include "mqtt.h"
#include "mqtt_join.h"
#include "ota.h"
#include "uarts.h"
#include "utils/fs.h"
#include "utils/json.h"
#include "xzg_parts.h"
#include "automation_hooks.h"

static const char *TAG = "ir_glue";
extern ThisConfigStruct hwConfig;
extern MqttConfigStruct mqttCfg;
extern SystemConfigStruct systemCfg;

_Static_assert(MQTT_JOIN_MAX == IR_JSON_MAX, "longest IR message");

// ---- settings ----
IrConfigStruct irCfg;

void ir_cfg_to_json(const IrConfigStruct *s, cJSON *o)
{
    cJSON_AddNumberToObject(o, "irDuty", s->duty);
    cJSON_AddNumberToObject(o, "irIdle", s->idle);
    cJSON_AddNumberToObject(o, "irJoin", s->join);
    cJSON_AddNumberToObject(o, "irMute", s->mute);
    cJSON_AddNumberToObject(o, "irRxHz", s->rx_hz);
    cJSON_AddBoolToObject(o, "irRxPub", s->rx_pub);
}

// a missing key keeps its value; false = not a whole number of the field's type (the ranges are checked by the component)
static bool num(const cJSON *o, const char *key, int max, int *out)
{
    const cJSON *v = cJSON_GetObjectItem(o, key);
    if (!v)
        return true;
    if (!cJSON_IsNumber(v) || !(v->valuedouble >= 0 && v->valuedouble <= max) || v->valuedouble != floor(v->valuedouble))
        return false;
    *out = v->valueint;
    return true;
}

static bool cfg_overlay(ir_settings_t *s, const cJSON *o)
{
    int duty = s->duty, idle = s->idle, join = s->join, mute = s->mute, hz = (int)s->rx_hz;
    if (!num(o, "irDuty", UINT8_MAX, &duty) || !num(o, "irIdle", UINT8_MAX, &idle) || !num(o, "irJoin", UINT8_MAX, &join) ||
        !num(o, "irMute", UINT16_MAX, &mute) || !num(o, "irRxHz", IR_MOD_MAX, &hz))
        return false;
    *s = (ir_settings_t){.duty = duty, .idle = idle, .join = join, .mute = mute, .rx_hz = hz, .rx_pub = getBoolFromJson(o, "irRxPub", s->rx_pub)};
    return true;
}

void ir_cfg_from_json(IrConfigStruct *c, const cJSON *o)
{
    *c = (IrConfigStruct)IR_SETTINGS_DEFAULT;
    cfg_overlay(c, o);
}

static void cfg_store(const ir_settings_t *s) // also called by the component after <topic>/ir/cmd/settings
{
    irCfg = *s;
    saveIrConfig(&irCfg);
}

void ir_glue_cfg_json(cJSON *obj)
{
    ir_settings_t s;
    xzg_ir_get_settings(&s);
    ir_cfg_to_json(&s, obj);
}

bool ir_glue_cfg_save(const cJSON *cfg)
{
    ir_settings_t s;
    xzg_ir_get_settings(&s);
    if (!cfg_overlay(&s, cfg) || xzg_ir_set_settings(&s) != ESP_OK)
        return false;
    cfg_store(&s);
    return true;
}

// ---- MQTT ----
static bool ha_on(void) { return mqttCfg.discovery; }
static bool homed_on(void) { return mqttCfg.homed; }
static const char *ha_prefix(void) { return mqttCfg.haPrefix; }
static const char *homed_prefix(void) { return mqttCfg.homedPrefix; }
static const char *device_id(void) { return systemCfg.deviceId; }

static mqtt_join_t s_join; // MQTT task only

void ir_glue_mqtt_connected(void) { ir_mqtt_on_connect(); }
void ir_glue_mqtt_disconnected(void) { mqtt_join_reset(&s_join); }
void ir_glue_ha_birth(void) { ir_mqtt_on_ha_birth(); }

bool ir_glue_mqtt_data(const esp_mqtt_event_t *ev)
{
    mqtt_join_res_t r;
    if (ev->current_data_offset == 0)
    {
        if (!ir_mqtt_is_topic(ev->topic, ev->topic_len))
        {
            mqtt_join_reset(&s_join);
            return false;
        }
        if (ev->data_len >= ev->total_data_len) // complete: no copy
            return ir_mqtt_on_data(ev->topic, ev->topic_len, ev->data, ev->data_len, ev->retain);
        r = mqtt_join_begin(&s_join, ev->topic, ev->topic_len, ev->data, ev->data_len, ev->total_data_len, ev->retain);
        if (r == MQTT_JOIN_TOO_LONG && !ev->retain)
            ir_mqtt_reject(ev->topic, ev->topic_len, ev->total_data_len > MQTT_JOIN_MAX ? "tooLong" : "noMem");
    }
    else
        r = mqtt_join_add(&s_join, ev->data, ev->data_len, ev->current_data_offset, ev->total_data_len);
    if (r == MQTT_JOIN_DONE)
    {
        ir_mqtt_on_data(s_join.topic, strlen(s_join.topic), s_join.buf, s_join.total, s_join.retained);
        mqtt_join_reset(&s_join);
    }
    return r != MQTT_JOIN_NONE;
}

// ---- web ----
esp_err_t ir_glue_register(httpd_handle_t server)
{
    static const ir_http_hooks_t hooks = {.register_uri = access_register};
    return ir_http_register(server, &hooks);
}

// ---- start ----
// Flash erase stops the RMT interrupt for longer than its memory lasts: the code on the air would be damaged.
// A release check or a download into RAM does not, so neither may refuse a send.
static bool blocked(void) { return uarts_flash_mode() || ota_writing(); }

static void ir_notify(const char *event, const char *json)
{
    events_send(event, json);
#if CONFIG_XZG_AUTOMATION
    au_glue_ir_event(event, json);
#endif
}

void ir_glue_start(void)
{
    static const ir_mqtt_io_t io = {.pub = mqtt_zb_publish, .sub = mqtt_zb_subscribe, .base = mqtt_base_topic};
    static const ir_disc_io_t disc = {.ha_enabled = ha_on, .ha_prefix = ha_prefix, .homed_enabled = homed_on, .homed_prefix = homed_prefix,
                                      .device_id = device_id, .ha_device = mqtt_ha_device_json};
    ir_mqtt_set_io(&io);
    ir_disc_set_io(&disc);

    const bool store = persist_state() == PERSIST_OK; // never the web filesystem: updates erase it
    const size_t total = store ? persist_total_bytes() : 0;
    const bool psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
    const uint16_t room = total >= (4u << 20) ? 128 : total >= (1u << 20) ? 64 : 24;
    const xzg_ir_config_t c = {
        .tx_pin = hwConfig.mist.irTxPin,
        .rx_pin = hwConfig.mist.irRxPin,
        .tx_inverted = hwConfig.mist.irTxPlr == 0,
        .rx_inverted = hwConfig.mist.irRxPlr != 0,
        .root = store ? XZG_PERSIST_BASE "/ir" : NULL,
        .max_presets = psram || room < 48 ? room : 48,
        .max_bytes = room == 128 ? 512 * 1024 : room == 64 ? 256 * 1024 : 48 * 1024,
        .fs_free = persist_free_bytes,
        .blocked = blocked,
        .settings = irCfg,
        .settings_changed = cfg_store,
        .notify = ir_notify,
#if CONFIG_XZG_AUTOMATION
        .received = au_glue_ir_received,
#endif
    };
    esp_err_t e = xzg_ir_start(&c);
    if (e != ESP_OK)
        ESP_LOGE(TAG, "start (TX GPIO %d, RX GPIO %d): %s", c.tx_pin, c.rx_pin, esp_err_to_name(e));
}
#endif // CONFIG_XZG_IR
