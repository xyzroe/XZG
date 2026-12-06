#include "ble_proxy_glue.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esphome_bt_proxy.h"
#include "config.h"
#include "utils/json.h"
#include "esp_mac.h"
#include "mdns.h"
#include "lwip/sockets.h"
#include "const/version.h"
#include "access.h"
static const char *TAG = "ble_glue";
BleProxyConfigStruct bleProxyCfg;

void serializeBleProxyConfigToJson(const BleProxyConfigStruct *c, cJSON *o)
{
    cJSON_AddBoolToObject(o, "bleEnbl", c->bleEnbl);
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

void deserializeBleProxyConfigFromJson(BleProxyConfigStruct *c, const cJSON *o)
{
    c->bleEnbl = getBoolFromJson(o, "bleEnbl", false);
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

void saveBleProxyConfig(const BleProxyConfigStruct *c)
{
    cJSON *j = cJSON_CreateObject();
    serializeBleProxyConfigToJson(c, j);
    saveJsonToNvs("bleCfg", j);
    cJSON_Delete(j);
}

void loadBleProxyConfig(BleProxyConfigStruct *c)
{
    cJSON *j = loadJsonFromNvs("bleCfg");
    if (!j) j = cJSON_CreateObject();
    deserializeBleProxyConfigFromJson(c, j);
    cJSON_Delete(j);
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

void ble_proxy_glue_start(void)
{
    if (!bleProxyCfg.bleEnbl) {
        // ESP32 reserves ~100 KB of DRAM for the BT controller whenever BT is linked; give it back when BLE is off
        // (irreversible until reboot, which is exactly what saving the BLE page does).
        log_heap("off pre");
        esp_err_t e = esphome_bt_proxy_release_memory();
        ESP_LOGI(TAG, "bt mem release: %s", esp_err_to_name(e));
        log_heap("off post");
        return;
    }
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_ETH); // keeps the device identity Home Assistant already knows
    esphome_bt_proxy_config_t c = ESPHOME_BT_PROXY_CONFIG_DEFAULT();
    c.node_name = systemCfg.deviceId;
    c.friendly_name = systemCfg.deviceId; // keep "XZG-XXXX" upper-case in HA (node name is slugified for mDNS)
    c.server_info = "XZG BLE proxy";
    c.project_name = "xyzroe.XZG";
    c.project_version = VERSION;
    c.model = "XZG";
    c.manufacturer = "xyzroe";
    c.network = "ethernet";
    c.mac = mac;
    c.max_clients = bleProxyCfg.bleMaxCli;
    c.max_connections = bleProxyCfg.bleMaxConn;
    c.accept_cb = accept_cb;
    c.noise_psk_b64 = bleProxyCfg.bleKey;
    c.active_scan = bleProxyCfg.bleMode == 1;
    c.scan_interval_ms = bleProxyCfg.bleScanInt;
    c.scan_window_ms = bleProxyCfg.bleScanWin;
    c.rssi_min = bleProxyCfg.bleRssiMin;
    c.dedupe_ms = bleProxyCfg.bleDedupMs;
    c.rate_max = bleProxyCfg.bleRateMax;
    c.batch_ms = bleProxyCfg.bleBatchMs;
    c.allow = bleProxyCfg.bleAllow;
    c.deny = bleProxyCfg.bleDeny;
    esp_err_t e = esphome_bt_proxy_start(&c);
    if (e != ESP_OK) ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(e));
}

// _esphomelib._tcp so Home Assistant discovers the proxy; net_mdns_start() calls this after mdns_init()
void ble_proxy_glue_mdns(void)
{
    if (bleProxyCfg.bleEnbl) esphome_bt_proxy_mdns_register();
}

int ble_proxy_clients(void)
{
    esphome_bt_proxy_status_t st;
    esphome_bt_proxy_get_status(&st);
    return st.clients;
}

cJSON *ble_proxy_status_json(void)
{
    cJSON *o = cJSON_CreateObject();
    esphome_bt_proxy_status_t st;
    esphome_bt_proxy_get_status(&st);
    cJSON_AddNumberToObject(o, "advRate", st.adv_rate);
    cJSON_AddNumberToObject(o, "advDropped", st.adv_dropped);
    cJSON_AddNumberToObject(o, "clients", st.clients);
    cJSON_AddNumberToObject(o, "connUsed", st.conn_used);
    cJSON_AddNumberToObject(o, "connMax", bleProxyCfg.bleMaxConn);
    cJSON_AddNumberToObject(o, "heapMin", st.heap_min);
    cJSON_AddNumberToObject(o, "heapFree", st.heap_free);
    cJSON_AddNumberToObject(o, "heapLargest", st.heap_largest);
    cJSON *arr = cJSON_AddArrayToObject(o, "devices");
    esphome_bt_proxy_device_t dev[20];
    size_t n = esphome_bt_proxy_get_devices(dev, 20);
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
