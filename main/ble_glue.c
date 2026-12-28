#include "ble_glue.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xzg_ble.h"
#include "xzg_ble_proxy.h"
#if CONFIG_XZG_BLE_PARSE
#include "ble_http.h"
#include "ble_mqtt.h"
#include "events.h"
#include "mqtt.h"
#include "utils/fs.h"
#include "xzg_parts.h"
#endif
#include "config.h"
#include "utils/json.h"
#include "esp_mac.h"
#include "mdns.h"
#include "lwip/sockets.h"
#include "const/version.h"
#include "access.h"
#if CONFIG_XZG_AUTOS && CONFIG_XZG_BLE_PARSE
void auto_glue_ble_change(const ble_change_t *c); // auto_glue.c: copy + post to the automations queue, never blocks
#endif
static const char *TAG = "ble_glue";
BleConfigStruct bleCfg;

#if CONFIG_XZG_BLE_PARSE
#define HAS_PARSER 1
#else
#define HAS_PARSER 0
#endif

void ble_cfg_to_json(const BleConfigStruct *c, cJSON *o)
{
    cJSON_AddNumberToObject(o, "bleRole", c->bleRole);
    cJSON_AddNumberToObject(o, "bleAvail", c->bleAvail);
    cJSON_AddNumberToObject(o, "blePubInt", c->blePubInt);
    cJSON_AddStringToObject(o, "bleKey", c->bleKey);
    cJSON_AddNumberToObject(o, "bleMode", c->bleMode);
    cJSON_AddNumberToObject(o, "bleScanInt", c->bleScanInt);
    cJSON_AddNumberToObject(o, "bleScanWin", c->bleScanWin);
    cJSON_AddNumberToObject(o, "bleMaxConn", c->bleMaxConn);
    cJSON_AddNumberToObject(o, "bleMaxCli", c->bleMaxCli);
    cJSON_AddNumberToObject(o, "bleRssiMin", c->bleRssiMin);
    cJSON_AddNumberToObject(o, "bleDedupMs", c->bleDedupMs);
    cJSON_AddNumberToObject(o, "bleRateMax", c->bleRateMax);
    cJSON_AddNumberToObject(o, "bleBatchMs", c->bleBatchMs);
    cJSON_AddStringToObject(o, "bleAllow", c->bleAllow);
    cJSON_AddStringToObject(o, "bleDeny", c->bleDeny);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void ble_cfg_from_json(BleConfigStruct *c, const cJSON *o)
{
    // bleEnbl: firmware before the parser, only read (stored settings, old backups)
    const int role = getIntFromJson(o, "bleRole", getBoolFromJson(o, "bleEnbl", false) ? BLE_ROLE_PROXY : BLE_ROLE_OFF);
    c->bleRole = role == BLE_ROLE_PROXY || (role == BLE_ROLE_PARSE && HAS_PARSER) ? role : BLE_ROLE_OFF;
    c->bleAvail = clampi(getIntFromJson(o, "bleAvail", 30), 1, 1440);
    c->blePubInt = clampi(getIntFromJson(o, "blePubInt", 10), 0, 3600);
    strlcpy(c->bleKey, getStringFromJson(o, "bleKey", ""), sizeof c->bleKey);
    c->bleMode = clampi(getIntFromJson(o, "bleMode", 0), 0, 1);
    c->bleScanInt = clampi(getIntFromJson(o, "bleScanInt", 100), 3, 10240);
    c->bleScanWin = clampi(getIntFromJson(o, "bleScanWin", 50), 3, 10240);
    if (c->bleScanWin > c->bleScanInt) c->bleScanWin = c->bleScanInt;
    c->bleMaxConn = clampi(getIntFromJson(o, "bleMaxConn", 2), 1, 3);
    c->bleMaxCli = clampi(getIntFromJson(o, "bleMaxCli", 2), 1, 4);
    c->bleRssiMin = clampi(getIntFromJson(o, "bleRssiMin", -95), -127, 0);
    c->bleDedupMs = clampi(getIntFromJson(o, "bleDedupMs", 1000), 0, 60000);
    c->bleRateMax = clampi(getIntFromJson(o, "bleRateMax", 50), 0, 1000);
    c->bleBatchMs = clampi(getIntFromJson(o, "bleBatchMs", 100), 0, 5000);
    strlcpy(c->bleAllow, getStringFromJson(o, "bleAllow", ""), sizeof c->bleAllow);
    strlcpy(c->bleDeny, getStringFromJson(o, "bleDeny", ""), sizeof c->bleDeny);
}

extern SystemConfigStruct systemCfg;

static void log_heap(const char *tag)
{
    ESP_LOGI(TAG, "heap %s %u/%u/%u", tag, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static bool accept_cb(int fd, void *ctx)
{
    (void)ctx;
    return access_fd_allowed(fd, 8u); // firmware IP allow/deny lists
}

static void proxy_start(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_ETH); // keeps the device identity Home Assistant already knows
    xzg_ble_proxy_config_t c = XZG_BLE_PROXY_CONFIG_DEFAULT();
    c.node_name = systemCfg.deviceId;
    c.friendly_name = systemCfg.deviceId; // keep "XZG-XXXX" upper-case in HA (node name is slugified for mDNS)
    c.server_info = "XZG BLE proxy";
    c.project_name = "xyzroe.XZG";
    c.project_version = VERSION;
    c.model = "XZG";
    c.manufacturer = "xyzroe";
    c.network = "ethernet";
    c.mac = mac;
    c.max_clients = bleCfg.bleMaxCli;
    c.max_connections = bleCfg.bleMaxConn;
    c.accept_cb = accept_cb;
    c.noise_psk_b64 = bleCfg.bleKey;
    c.active_scan = bleCfg.bleMode == 1;
    c.scan_interval_ms = bleCfg.bleScanInt;
    c.scan_window_ms = bleCfg.bleScanWin;
    c.rssi_min = bleCfg.bleRssiMin;
    c.dedupe_ms = bleCfg.bleDedupMs;
    c.rate_max = bleCfg.bleRateMax;
    c.batch_ms = bleCfg.bleBatchMs;
    c.allow = bleCfg.bleAllow;
    c.deny = bleCfg.bleDeny;
    esp_err_t e = xzg_ble_proxy_start(&c);
    if (e != ESP_OK) ESP_LOGE(TAG, "proxy start: %s", esp_err_to_name(e));
}

// ---- parser ----
#if CONFIG_XZG_BLE_PARSE
extern MqttConfigStruct mqttCfg;

static bool ha_on(void) { return mqttCfg.discovery; }
static bool homed_on(void) { return mqttCfg.homed; }
static const char *ha_prefix(void) { return mqttCfg.haPrefix; }
static const char *homed_prefix(void) { return mqttCfg.homedPrefix; }
static const char *device_id(void) { return systemCfg.deviceId; }
static const char *root(void) { return persist_state() == PERSIST_OK ? XZG_PERSIST_BASE "/ble" : NULL; } // never the web filesystem: updates erase it

static void mqtt_io(void)
{
    static const ble_mqtt_io_t io = {.pub = mqtt_zb_publish, .base = mqtt_base_topic, .device_id = device_id, .ha_enabled = ha_on,
                                     .ha_prefix = ha_prefix, .homed_enabled = homed_on, .homed_prefix = homed_prefix};
    ble_mqtt_set_io(&io);
}

static void parser_start(void)
{
    mqtt_io();
    const xzg_ble_config_t c = {
        .root = root(),
        .scan_interval_ms = bleCfg.bleScanInt,
        .scan_window_ms = bleCfg.bleScanWin,
        .rssi_min = bleCfg.bleRssiMin,
        .avail_min = bleCfg.bleAvail,
        .pub_s = bleCfg.blePubInt,
        .notify = events_send,
#if CONFIG_XZG_AUTOS
        .change = auto_glue_ble_change,
#endif
    };
    esp_err_t e = xzg_ble_start(&c);
    if (e != ESP_OK) ESP_LOGE(TAG, "parser start: %s", esp_err_to_name(e));
}

esp_err_t ble_glue_register(httpd_handle_t server)
{
    static const ble_http_hooks_t hooks = {.register_uri = access_register};
    return ble_http_register(server, &hooks);
}

void ble_glue_mqtt_connected(void)
{
    static bool told; // off or proxy: devices of an earlier parser must not stay online with old values
    if (bleCfg.bleRole == BLE_ROLE_PARSE)
        ble_mqtt_on_connect();
    else if (!told && root())
    {
        mqtt_io();
        told = ble_mqtt_offline(root());
    }
}
void ble_glue_ha_birth(void) { if (bleCfg.bleRole == BLE_ROLE_PARSE) ble_mqtt_on_ha_birth(); }

char *ble_glue_export(void) { return root() ? xzg_ble_export(root()) : NULL; }
esp_err_t ble_glue_import(const char *json) { return root() ? xzg_ble_import(root(), json) : json ? ESP_ERR_INVALID_STATE : ESP_OK; }
#else
static void parser_start(void) {}
esp_err_t ble_glue_register(httpd_handle_t server) { return ESP_OK; }
void ble_glue_mqtt_connected(void) {}
void ble_glue_ha_birth(void) {}
char *ble_glue_export(void) { return NULL; }
esp_err_t ble_glue_import(const char *json) { return ESP_OK; }
#endif

void ble_glue_start(void)
{
    if (bleCfg.bleRole == BLE_ROLE_PROXY)
        proxy_start();
    else if (bleCfg.bleRole == BLE_ROLE_PARSE)
        parser_start();
    else
    {
        // ESP32 reserves ~100 KB of DRAM for the BT controller whenever BT is linked; give it back when BLE is off
        // (irreversible until reboot, which is exactly what saving the BLE page does).
        log_heap("off pre");
        esp_err_t e = xzg_ble_release_memory();
        ESP_LOGI(TAG, "bt mem release: %s", esp_err_to_name(e));
        log_heap("off post");
    }
}

// _esphomelib._tcp so Home Assistant discovers the proxy; net_mdns_start() calls this after mdns_init()
void ble_glue_mdns(void)
{
    if (bleCfg.bleRole == BLE_ROLE_PROXY) xzg_ble_proxy_mdns_register();
}

void ble_glue_page_json(cJSON *o)
{
    ble_cfg_to_json(&bleCfg, o);
    cJSON_AddBoolToObject(o, "bleParse", HAS_PARSER);
}

void ble_glue_root_status(cJSON *o)
{
    cJSON_AddNumberToObject(o, "bleOn", bleCfg.bleRole != BLE_ROLE_OFF);
    cJSON_AddNumberToObject(o, "bleRole", bleCfg.bleRole);
    if (bleCfg.bleRole == BLE_ROLE_PROXY)
    {
        xzg_ble_proxy_status_t st;
        xzg_ble_proxy_get_status(&st);
        cJSON_AddNumberToObject(o, "bleCln", st.clients);
    }
#if CONFIG_XZG_BLE_PARSE
    if (bleCfg.bleRole == BLE_ROLE_PARSE)
        cJSON_AddNumberToObject(o, "bleDev", xzg_ble_online());
#endif
}

cJSON *ble_glue_status_json(void)
{
    cJSON *o = cJSON_CreateObject();
    xzg_ble_proxy_status_t st;
    xzg_ble_proxy_get_status(&st);
    st.err ? cJSON_AddStringToObject(o, "err", st.err) : cJSON_AddNullToObject(o, "err"); // noMem, scan
    cJSON_AddNumberToObject(o, "advRate", st.adv_rate);
    cJSON_AddNumberToObject(o, "advDropped", st.adv_dropped);
    cJSON_AddNumberToObject(o, "clients", st.clients);
    cJSON_AddNumberToObject(o, "connUsed", st.conn_used);
    cJSON_AddNumberToObject(o, "connMax", bleCfg.bleMaxConn);
    cJSON_AddNumberToObject(o, "heapMin", st.heap_min);
    cJSON_AddNumberToObject(o, "heapFree", st.heap_free);
    cJSON_AddNumberToObject(o, "heapLargest", st.heap_largest);
    cJSON *arr = cJSON_AddArrayToObject(o, "devices");
    xzg_ble_proxy_device_t dev[20];
    size_t n = xzg_ble_proxy_get_devices(dev, 20);
    for (size_t i = 0; i < n; i++) {
        char mac[18];
        snprintf(mac, sizeof mac, "%02X:%02X:%02X:%02X:%02X:%02X", dev[i].mac[0], dev[i].mac[1], dev[i].mac[2],
                 dev[i].mac[3], dev[i].mac[4], dev[i].mac[5]);
        cJSON *d = cJSON_CreateObject();
        cJSON_AddStringToObject(d, "mac", mac);
        cJSON_AddStringToObject(d, "name", "");
        cJSON_AddNumberToObject(d, "rssi", dev[i].rssi);
        cJSON_AddNumberToObject(d, "age", dev[i].age_ms / 1000);
        cJSON_AddItemToArray(arr, d);
    }
    return o;
}
