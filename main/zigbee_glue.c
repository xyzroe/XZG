#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include <string.h>
#include "zigbee_glue.h"
#include "esp_log.h"
#include <stdlib.h>
#include <sys/param.h>
#include "config.h"
#include "esp_littlefs.h"
#include "esp_heap_caps.h"
#include "utils/fs.h"
#include "xzg_zigbee.h"
#include "zb_lib.h"
#include "xzg_zigbee_port.h"
#include "zb_mqtt.h"
#include "zb_disc.h"
#include "disc_homed.h"
#include "mqtt.h"
#include "mqtt_stream.h"
#include "events.h"
#include "esp_timer.h"
#include "zb_ctl.h"
#include "driver/uart.h"
#include "board.h"
#include "zb_adapter.h"
#include "zb_core.h"
#include "automation_hooks.h"

extern ThisConfigStruct hwConfig;

static uint32_t glue_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

void zb_sse_send(const char *event, const char *json) { events_send(event, json); } // xzg_zigbee_coordinator -> /events

void zigbee_mqtt_connected(void)
{
    if (zigbee_glue_line())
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
    return zigbee_glue_line() && zb_mqtt_on_data(topic, tlen, data, dlen);
}

#define TAG "zb_glue"


ZigbeeConfigStruct zbCfg;
extern SystemConfigStruct systemCfg;

const char *zigbee_lib_url(void)
{
    static char buf[GHM_MAX + sizeof(ZB_LIB_URL_DEFAULT)];
    return ghm_url(systemCfg.ghMirror, ZB_LIB_URL_DEFAULT, buf, sizeof(buf));
}

void zigbee_lib_apply(void)
{
    if (zigbee_glue_line()) zb_lib_set_url(zigbee_lib_url()); // no-op before the coordinator started
}
extern MqttConfigStruct mqttCfg; // mqttCfg.homedPrefix: the HOMEd prefix (as in main/mqtt.c)

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *o)
{
    cJSON_AddNumberToObject(o, "zbAdapter", c->zbAdapter);
    cJSON_AddStringToObject(o, "zbUrl", c->zbUrl);
    cJSON_AddNumberToObject(o, "zbBaud", c->zbBaud);
    cJSON_AddNumberToObject(o, "zbChannel", c->zbChannel);
    cJSON_AddNumberToObject(o, "zbMaxDev", c->zbMaxDev);
    // stored as a string ("default" or signed dBm): a JSON number is the old 0..30 value that was never applied
    char tp[8] = "default";
    if (c->zbTxPowerSet) snprintf(tp, sizeof(tp), "%d", c->zbTxPower);
    cJSON_AddStringToObject(o, "zbTxPower", tp);
}

static int num(const cJSON *o, const char *k, int def, int lo, int hi)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    int n = cJSON_IsNumber(v) ? v->valueint : (cJSON_IsString(v) ? atoi(v->valuestring) : def);
    return n < lo || n > hi ? def : n;
}

void zigbee_tx_power_parse(const cJSON *v, bool *set, int8_t *dbm)
{
    // old configs: a number 0..30 that no radio ever got -> default; new: "default" or "-30".."30" (the radio decides)
    *set = false;
    *dbm = 0;
    if (!cJSON_IsString(v) || !*v->valuestring || !strcmp(v->valuestring, "default")) return;
    char *end;
    long n = strtol(v->valuestring, &end, 10);
    if (*end || n < -30 || n > 30) return;
    *set = true;
    *dbm = (int8_t)n;
}

static void str(const cJSON *o, const char *k, char *dst, size_t sz, const char *def)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    strlcpy(dst, cJSON_IsString(v) ? v->valuestring : def, sz);
}

void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *o)
{
    c->zbAdapter = num(o, "zbAdapter", 0, 0, 4);
    str(o, "zbUrl", c->zbUrl, sizeof(c->zbUrl), "");
    c->zbBaud = num(o, "zbBaud", 0, 9600, 4000000); // 0 = auto: by adapter, see zigbee_effective_baud()
    c->zbChannel = num(o, "zbChannel", 0, 0, 26);
    // zbLibUrl of older configs is no longer used: the library is always ZB_LIB_URL_DEFAULT, through the GitHub mirror if set
    const cJSON *lu = cJSON_GetObjectItem(o, "zbLibUrl");
    if (cJSON_IsString(lu) && *lu->valuestring && !strstr(lu->valuestring, "/xzg_zigbee_coordinator/"))
        ESP_LOGW(TAG, "own library URL %s ignored, see docs/GITHUB_MIRROR.md", lu->valuestring);
    c->zbMaxDev = num(o, "zbMaxDev", 150, 1, 400);
    zigbee_tx_power_parse(cJSON_GetObjectItem(o, "zbTxPower"), &c->zbTxPowerSet, &c->zbTxPower);
    // zbHaDisc/zbHomedDisc/zbHaPrefix/zbHomedPrefix of older configs are ignored: the MQTT page owns discovery
}

// RST pulse via the board's control lines (role sequence of that UART, zb_ctl.c); no pin = soft reset only
static void glue_reset1(void) { zb_ctl_run(0, ZB_SEQ_RESET); }
static void glue_reset2(void) { zb_ctl_run(1, ZB_SEQ_RESET); }

int zigbee_glue_line(void)
{
    int n = board_uart_with_mode(&hwConfig, PORT_MODE_LOCAL);
    if (n)
        return n;
    return strncmp(zbCfg.zbUrl, "tcp://", 6) == 0 && zbCfg.zbUrl[6] ? ZB_LINE_TCP : ZB_LINE_OFF;
}

int zigbee_adapter_for_role(int role)
{
    return role == UART_ROLE_ZSTACK ? ZB_ADP_ZSTACK : role == UART_ROLE_EZSP ? ZB_ADP_EZSP : role == UART_ROLE_ZBOSS ? ZB_ADP_ZBOSS : -1;
}

// Baud of the Zigbee UART line: the saved value, or when it is 0 (never set) the one of the adapter: a ZBOSS NCP
// (ESP32-H2/C6) runs at 460800, Z-Stack and EZSP at 115200 (what radio_info.c tries first for each). EZSP firmware exists
// with 115200, 460800 and 921600 baud for the same board: radio_info_start() measures it on a local UART.
static uint32_t s_ezsp_baud;
void zigbee_ezsp_baud_found(uint32_t baud) { s_ezsp_baud = baud; }

uint32_t zigbee_effective_baud(int adapter)
{
    if (zbCfg.zbBaud)
        return zbCfg.zbBaud;
    if (adapter == ZB_ADP_EZSP && s_ezsp_baud && zigbee_glue_line() != ZB_LINE_TCP)
        return s_ezsp_baud;
    return adapter == ZB_ADP_ZBOSS ? 460800 : 115200;
}

static size_t fs_free(void)
{
    return persist_free_bytes(); // the filesystem that holds persist_zb_root()
}

// Device limit from what this board has at start (component docs/memory.md): no PSRAM 24 devices (measured with v0.5.6:
// 24 saved devices leave 63 KB at the lowest point; records above the limit stay on the flash, "skipped"), with PSRAM
// the records live there; the flash of the Zigbee filesystem allows about 5 KB per device next to a 16 KB reserve.
static unsigned zigbee_auto_max_devices(void)
{
    const size_t ps = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    unsigned ram = !ps ? 24 : ps < (1u << 20) ? 48 : ps < (3u << 20) ? 200 : 400;
    const size_t fl = persist_total_bytes();
    unsigned flash = fl > 16384 ? (unsigned)((fl - 16384) / 5120) : 8;
    return MIN(ram, MAX(flash, 8u));
}

unsigned zigbee_max_devices(int setting) // the setting, within what this board can hold
{
    return MIN(MIN(setting > 0 ? (unsigned)setting : 150u, zigbee_auto_max_devices()), (unsigned)CONFIG_XZG_ZIGBEE_MAX_DEVICES);
}

// The radio holds a network on another channel than the setting (adopted, or written by another tool): the setting follows
// the radio, never the other way round. Core task, at each start of the network.
static void on_network(uint8_t channel, uint16_t pan_id)
{
    if (zbCfg.zbChannel == channel)
        return;
    ESP_LOGW(TAG, "radio network %04x is on channel %u, setting was %u: saved", pan_id, channel, zbCfg.zbChannel);
    zbCfg.zbChannel = channel;
    saveZigbeeConfig(&zbCfg);
}

void zigbee_glue_start(void)
{
    const int line = zigbee_glue_line();
    if (!line)
        return;
    // UART1|2 = local UART of this board (uarts.c leaves it alone, no bridge port); TCP = remote tcp:// (zbUrl)
    const bool on_uart = line != ZB_LINE_TCP;
    const UartConfig *uc = line == ZB_LINE_UART2 ? &hwConfig.uart2 : &hwConfig.uart1;
    const char *bad = on_uart ? board_uart_modes_check(&hwConfig) : NULL;
    if (bad) {
        ESP_LOGE(TAG, "UART%d: %s", line, bad);
        return;
    }
    static const zb_mqtt_io_t io = {.pub = mqtt_zb_publish, .sub = mqtt_zb_subscribe, .base = mqtt_base_topic, .now_ms = glue_ms, .pub_gen = mqtt_zb_publish_gen};
    zb_mqtt_set_io(&io);
    zb_disc_set_io(&s_disc_io);
    zb_disc_homed_set_io(&io); // HOMEd Custom device definitions (mqtt/disc_homed.c), prefix = mqttCfg.homedPrefix
    zb_disc_homed_set_cfg(disc_homed_enabled, disc_homed_prefix); // live: polled in the core task
    xzg_zigbee_config_t c = {
        .adapter = (zb_adapter_type_t)(on_uart ? zigbee_adapter_for_role(uc->uartRole) : zbCfg.zbAdapter),
        .transport = on_uart ? (zb_transport_cfg_t){.url = "uart", .baud = zigbee_effective_baud((int)zigbee_adapter_for_role(uc->uartRole)), .rtscts = uc->flowCtrl,
                                                         .uart_num = line == ZB_LINE_UART2 ? UART_NUM_2 : UART_NUM_1,
                                                         .tx_pin = uc->txPin, .rx_pin = uc->rxPin,
                                                         .hw_reset = !zb_ctl_can_reset(line - 1) ? NULL : line == ZB_LINE_UART2 ? glue_reset2 : glue_reset1}
                                  : (zb_transport_cfg_t){.url = zbCfg.zbUrl, .baud = zigbee_effective_baud(zbCfg.zbAdapter), .tx_pin = -1, .rx_pin = -1},
        .channel = zbCfg.zbChannel,
        .lib_url = zigbee_lib_url(),
        .fs_root = persist_zb_root(),
        .fs_free = fs_free,
        .on_network = on_network,
        .max_devices = zigbee_max_devices(zbCfg.zbMaxDev),
        .tx_power_set = zbCfg.zbTxPowerSet,
        .tx_power = zbCfg.zbTxPower,
#if CONFIG_XZG_AUTOMATION
        .change = au_glue_zb_change,
#endif
    };
    esp_err_t e = xzg_zigbee_start(&c);
    ESP_LOGI(TAG, "local coordinator %s: %s", on_uart ? (line == ZB_LINE_UART2 ? "uart2" : "uart1") : zbCfg.zbUrl, esp_err_to_name(e));
}

bool zigbee_line_bytes(uint32_t *rx, uint32_t *tx)
{
    const zb_adapter_ops_t *a = zb_core_adapter();
    zb_adapter_info_t in = {0};
    if (!a || !a->get_info || a->get_info(&in) != ESP_OK)
        return false;
    *rx = in.tr.rx_bytes;
    *tx = in.tr.tx_bytes;
    return true;
}

// Compact copy of the §4 status for the root status (same pattern as wgEn/wgConnect, bleOn/bleCln)
bool zigbee_pairing_open(void) { return zb_core_ready() && zb_core_permit_left() > 0; }

void zigbee_root_status(cJSON *r)
{
    const int line = zigbee_glue_line();
    cJSON_AddNumberToObject(r, "zbOn", line != ZB_LINE_OFF);
    if (!line)
        return;
    cJSON *s = xzg_zigbee_status_json();
    const cJSON *t = cJSON_GetObjectItem(s, "transport");
    cJSON_AddStringToObject(r, "zbState", cJSON_GetStringValue(cJSON_GetObjectItem(s, "state")));
    cJSON_AddStringToObject(r, "zbLine", line == ZB_LINE_UART2 ? "uart2" : line == ZB_LINE_UART1 ? "uart1" : "tcp");
    if (line == ZB_LINE_TCP)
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
