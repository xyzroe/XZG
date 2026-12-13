#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <string.h>
#include "zigbee_glue.h"
#include "esp_log.h"
#include <stdlib.h>
#include <sys/param.h>
#include "config.h"
#include "xzg_zigbee.h"
#include "zb_mqtt.h"
#include "zb_disc.h"
#include "disc_homed.h"
#include "mqtt.h"
#include "events.h"
#include "esp_timer.h"
#include "zb_ctl.h"
#include "driver/uart.h"

extern ThisConfigStruct hwConfig;

static uint32_t glue_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

void zb_sse_send(const char *event, const char *json) { events_send(event, json); } // components/xzg_zigbee -> /events

void zigbee_mqtt_connected(void)
{
    if (zbCfg.zbMode)
    {
        zb_mqtt_on_connect();
        zb_disc_on_connect(); // HA discovery: retained configs again (the broker may be new)
    }
}

// HA discovery transport (mqtt/disc_ha.c). Settings are read when a config is sent, so they are live.
extern MqttConfigStruct mqttCfg;
extern SystemConfigStruct systemCfg;
static bool disc_ha_enabled(void) { return zbCfg.zbHaDisc; }
static const char *disc_device_id(void) { return systemCfg.deviceId; } // via_device of every zigbee device
static const char *disc_ha_prefix(void) { return zbCfg.zbHaPrefix[0] ? zbCfg.zbHaPrefix : mqttCfg.haPrefix; }
static bool disc_homed_enabled(void) { return zbCfg.zbHomedDisc; }
// HOMEd prefix; empty = same as the MQTT page (homedPrefix)
static const char *disc_homed_prefix(void) { return zbCfg.zbHomedPrefix[0] ? zbCfg.zbHomedPrefix : mqttCfg.homedPrefix; }
static const zb_disc_io_t s_disc_io = {.pub = mqtt_zb_publish, .base = mqtt_base_topic, .ha_prefix = disc_ha_prefix,
                                       .device_id = disc_device_id, .enabled = disc_ha_enabled};

bool zigbee_mqtt_data(const char *topic, int tlen, const char *data, int dlen)
{
    return zbCfg.zbMode && zb_mqtt_on_data(topic, tlen, data, dlen);
}

#define TAG "zb_glue"

ZigbeeConfigStruct zbCfg;
extern MqttConfigStruct mqttCfg; // mqttCfg.homedPrefix: the HOMEd prefix (as in main/mqtt.c)

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *o)
{
    cJSON_AddNumberToObject(o, "zbMode", c->zbMode);
    cJSON_AddNumberToObject(o, "zbAdapter", c->zbAdapter);
    cJSON_AddNumberToObject(o, "zbUart", c->zbUart);
    cJSON_AddStringToObject(o, "zbUrl", c->zbUrl);
    cJSON_AddNumberToObject(o, "zbBaud", c->zbBaud);
    cJSON_AddNumberToObject(o, "zbChannel", c->zbChannel);
    cJSON_AddStringToObject(o, "zbLibUrl", c->zbLibUrl);
    cJSON_AddNumberToObject(o, "zbMaxDev", c->zbMaxDev);
    cJSON_AddBoolToObject(o, "zbHaDisc", c->zbHaDisc);
    cJSON_AddBoolToObject(o, "zbHomedDisc", c->zbHomedDisc);
    cJSON_AddNumberToObject(o, "zbTxPower", c->zbTxPower);
    cJSON_AddStringToObject(o, "zbHaPrefix", c->zbHaPrefix);
    cJSON_AddStringToObject(o, "zbHomedPrefix", c->zbHomedPrefix);
}

// HA discovery prefix: no MQTT wildcards or separators, at most 31 characters
static bool ha_prefix_ok(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= 32)
        return false;
    for (; *s; s++)
        if (*s == '/' || *s == '+' || *s == '#' || *s == ' ')
            return false;
    return true;
}

static int num(const cJSON *o, const char *k, int def, int lo, int hi)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    int n = cJSON_IsNumber(v) ? v->valueint : (cJSON_IsString(v) ? atoi(v->valuestring) : def);
    return n < lo || n > hi ? def : n;
}

static void str(const cJSON *o, const char *k, char *dst, size_t sz, const char *def)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    strlcpy(dst, cJSON_IsString(v) ? v->valuestring : def, sz);
}

static bool flag(const cJSON *o, const char *k, bool def)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    if (cJSON_IsBool(v)) return cJSON_IsTrue(v);
    if (cJSON_IsNumber(v)) return v->valueint != 0;
    if (cJSON_IsString(v)) return strcmp(v->valuestring, "on") == 0 || strcmp(v->valuestring, "1") == 0 || strcmp(v->valuestring, "true") == 0;
    return def;
}

void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *o)
{
    c->zbMode = num(o, "zbMode", 0, 0, 1);
    c->zbAdapter = num(o, "zbAdapter", 0, 0, 4);
    c->zbUart = num(o, "zbUart", 0, 0, 2);
    str(o, "zbUrl", c->zbUrl, sizeof(c->zbUrl), "");
    c->zbBaud = num(o, "zbBaud", 115200, 9600, 4000000);
    c->zbChannel = num(o, "zbChannel", 0, 0, 26);
    str(o, "zbLibUrl", c->zbLibUrl, sizeof(c->zbLibUrl), "");
    c->zbMaxDev = num(o, "zbMaxDev", 150, 1, 400);
    c->zbHaDisc = flag(o, "zbHaDisc", true);
    c->zbHomedDisc = flag(o, "zbHomedDisc", false);
    c->zbTxPower = num(o, "zbTxPower", 0, 0, 30);
    // absent (older saved config, forms without the field) = keep the current value ("" = MQTT page prefix)
    const cJSON *hp = cJSON_GetObjectItem(o, "zbHaPrefix");
    if (cJSON_IsString(hp) && (!hp->valuestring[0] || ha_prefix_ok(hp->valuestring)))
        strlcpy(c->zbHaPrefix, hp->valuestring, sizeof(c->zbHaPrefix));
    const cJSON *mp = cJSON_GetObjectItem(o, "zbHomedPrefix"); // same rules, single topic level, <= 23 chars
    if (cJSON_IsString(mp) && (!mp->valuestring[0] || (ha_prefix_ok(mp->valuestring) && strlen(mp->valuestring) < sizeof(c->zbHomedPrefix))))
        strlcpy(c->zbHomedPrefix, mp->valuestring, sizeof(c->zbHomedPrefix));
}

void saveZigbeeConfig(const ZigbeeConfigStruct *c)
{
    cJSON *j = cJSON_CreateObject();
    serializeZigbeeConfigToJson(c, j);
    saveJsonToNvs("zbCfg", j);
    cJSON_Delete(j);
}

void loadZigbeeConfig(ZigbeeConfigStruct *c)
{
    cJSON *j = loadJsonFromNvs("zbCfg");
    cJSON *e = j ? j : cJSON_CreateObject();
    deserializeZigbeeConfigFromJson(c, e);
    cJSON_Delete(e);
}

// RST pulse via the board's control lines (role sequence of that UART, zb_ctl.c); no pin = soft reset only
static void glue_reset1(void) { zb_ctl_run(0, ZB_SEQ_RESET); }
static void glue_reset2(void) { zb_ctl_run(1, ZB_SEQ_RESET); }

void zigbee_glue_start(void)
{
    if (!zbCfg.zbMode)
        return;
    // zbUart 0 = remote tcp:// (zbUrl); 1|2 = local UART1|2 of this board (uarts.c leaves it alone, no bridge port)
    const UartConfig *uc = zbCfg.zbUart == 2 ? &hwConfig.uart2 : &hwConfig.uart1;
    if (zbCfg.zbUart && (uc->txPin == GPIO_NUM_NC || uc->rxPin == GPIO_NUM_NC)) {
        ESP_LOGE(TAG, "UART%d has no pins on this board", zbCfg.zbUart);
        return;
    }
    static const zb_mqtt_io_t io = {.pub = mqtt_zb_publish, .sub = mqtt_zb_subscribe, .base = mqtt_base_topic, .now_ms = glue_ms};
    zb_mqtt_set_io(&io);
    zb_disc_set_io(&s_disc_io);
    zb_disc_homed_set_io(&io); // HOMEd Custom device definitions (mqtt/disc_homed.c), prefix = mqttCfg.homedPrefix
    zb_disc_homed_set_cfg(disc_homed_enabled, disc_homed_prefix); // live: polled in the core task
    xzg_zigbee_config_t c = {
        .adapter = (zb_adapter_type_t)zbCfg.zbAdapter,
        .transport = zbCfg.zbUart ? (zb_transport_cfg_t){.url = "uart", .baud = zbCfg.zbBaud, .rtscts = uc->flowCtrl,
                                                         .uart_num = zbCfg.zbUart == 2 ? UART_NUM_2 : UART_NUM_1,
                                                         .tx_pin = uc->txPin, .rx_pin = uc->rxPin,
                                                         .hw_reset = !zb_ctl_can_reset(zbCfg.zbUart - 1) ? NULL : zbCfg.zbUart == 2 ? glue_reset2 : glue_reset1}
                                  : (zb_transport_cfg_t){.url = zbCfg.zbUrl, .baud = zbCfg.zbBaud, .tx_pin = -1, .rx_pin = -1},
        .channel = zbCfg.zbChannel,
        .lib_url = zbCfg.zbLibUrl,
        .max_devices = MIN(zbCfg.zbMaxDev ? zbCfg.zbMaxDev : 150, CONFIG_XZG_ZIGBEE_MAX_DEVICES),
        .ha_disc = zbCfg.zbHaDisc,
    };
    esp_err_t e = xzg_zigbee_start(&c);
    ESP_LOGI(TAG, "local coordinator %s: %s", zbCfg.zbUart ? (zbCfg.zbUart == 2 ? "uart2" : "uart1") : zbCfg.zbUrl, esp_err_to_name(e));
}

bool zigbee_glue_owns_uart(int n)
{
    return zbCfg.zbMode == 1 && zbCfg.zbUart == n;
}

cJSON *zigbee_status_json(void)
{
    return xzg_zigbee_status_json();
}
#endif // CONFIG_XZG_ZIGBEE
