#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <string.h>
#include "zigbee_glue.h"
#include "esp_log.h"
#include <stdlib.h>
#include <sys/param.h>
#include "config.h"
#include "xzg_zigbee.h"
#include "xzg_zigbee_port.h"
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

void zb_sse_send(const char *event, const char *json) { events_send(event, json); } // xzg_zigbee_coordinator -> /events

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
// Discovery switches and prefixes come from the MQTT page (mqttCfg), polled live: saving that page clears/re-sends.
static bool disc_ha_enabled(void) { return mqttCfg.discovery; }
static const char *disc_device_id(void) { return systemCfg.deviceId; } // via_device of every zigbee device
static const char *disc_ha_prefix(void) { return mqttCfg.haPrefix; }
static bool disc_homed_enabled(void) { return mqttCfg.homed; }
static const char *disc_homed_prefix(void) { return mqttCfg.homedPrefix; }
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
    cJSON_AddNumberToObject(o, "zbTxPower", c->zbTxPower);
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
    str(o, "zbLibUrl", c->zbLibUrl, sizeof(c->zbLibUrl), "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/zigbee-db");
    c->zbMaxDev = num(o, "zbMaxDev", 150, 1, 400);
    c->zbTxPower = num(o, "zbTxPower", 0, 0, 30);
    // zbHaDisc/zbHomedDisc/zbHaPrefix/zbHomedPrefix of older configs are ignored: the MQTT page owns discovery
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
        .fs_root = "/fs_data/zb",
        .max_devices = MIN(zbCfg.zbMaxDev ? zbCfg.zbMaxDev : 150, CONFIG_XZG_ZIGBEE_MAX_DEVICES),
    };
    esp_err_t e = xzg_zigbee_start(&c);
    ESP_LOGI(TAG, "local coordinator %s: %s", zbCfg.zbUart ? (zbCfg.zbUart == 2 ? "uart2" : "uart1") : zbCfg.zbUrl, esp_err_to_name(e));
}

bool zigbee_glue_owns_uart(int n)
{
    return zbCfg.zbMode == 1 && zbCfg.zbUart == n;
}

bool zigbee_uart_conflict(int n)
{
    const UartConfig *uc = n == 2 ? &hwConfig.uart2 : &hwConfig.uart1;
    return uc->txPin == GPIO_NUM_NC || uc->rxPin == GPIO_NUM_NC || systemCfg.workMode == n;
}

// Compact copy of the §4 status for the root status (same pattern as wgEn/wgConnect, bleOn/bleCln)
void zigbee_root_status(cJSON *r)
{
    cJSON_AddNumberToObject(r, "zbOn", zbCfg.zbMode);
    if (!zbCfg.zbMode)
        return;
    cJSON *s = xzg_zigbee_status_json();
    const cJSON *t = cJSON_GetObjectItem(s, "transport");
    cJSON_AddStringToObject(r, "zbState", cJSON_GetStringValue(cJSON_GetObjectItem(s, "state")));
    cJSON_AddStringToObject(r, "zbLine", zbCfg.zbUart == 2 ? "uart2" : zbCfg.zbUart == 1 ? "uart1" : "tcp");
    if (!zbCfg.zbUart)
        cJSON_AddStringToObject(r, "zbHost", zbCfg.zbUrl + 6); // host:port without "tcp://"
    cJSON_AddStringToObject(r, "zbAdapter", cJSON_GetStringValue(cJSON_GetObjectItem(s, "adapter")));
    cJSON_AddNumberToObject(r, "zbCh", cJSON_GetNumberValue(cJSON_GetObjectItem(s, "channel")));
    cJSON_AddStringToObject(r, "zbPan", cJSON_GetStringValue(cJSON_GetObjectItem(s, "panId")));
    cJSON_AddNumberToObject(r, "zbDev", cJSON_GetNumberValue(cJSON_GetObjectItem(s, "devices")));
    cJSON_AddNumberToObject(r, "zbJoin", cJSON_GetNumberValue(cJSON_GetObjectItem(s, "permitJoin")));
    cJSON_AddNumberToObject(r, "zbRx", t ? cJSON_GetNumberValue(cJSON_GetObjectItem(t, "rx")) : 0);
    cJSON_AddNumberToObject(r, "zbTx", t ? cJSON_GetNumberValue(cJSON_GetObjectItem(t, "tx")) : 0);
    cJSON_Delete(s);
}

cJSON *zigbee_status_json(void)
{
    return xzg_zigbee_status_json();
}
#endif // CONFIG_XZG_ZIGBEE
