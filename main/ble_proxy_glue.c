#include "ble_proxy_glue.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esphome_ble_proxy.h"
#include "config.h"
#include "utils/json.h"

static const char *TAG = "ble_glue";
BleProxyConfigStruct bleProxyCfg;

#define DEV_MAX 20
typedef struct { uint64_t addr; int8_t rssi; uint32_t ts; } dev_t_;
static dev_t_ s_dev[DEV_MAX];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_dev_seen_total; // adverts that passed the filter

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

void serializeBleProxyConfigToJson(const BleProxyConfigStruct *c, cJSON *o)
{
    cJSON_AddBoolToObject(o, "bleEnbl", c->bleEnbl);
    cJSON_AddStringToObject(o, "bleName", c->bleName);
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
    strlcpy(c->bleName, getStringFromJson(o, "bleName", "xzg-ble"), sizeof c->bleName);
    strlcpy(c->bleKey, getStringFromJson(o, "bleKey", ""), sizeof c->bleKey);
    c->bleMode = clampi(getIntFromJson(o, "bleMode", 0), 0, 1);
    c->bleScanInt = clampi(getIntFromJson(o, "bleScanInt", 100), 3, 10240);
    c->bleScanWin = clampi(getIntFromJson(o, "bleScanWin", 50), 3, 10240);
    if (c->bleScanWin > c->bleScanInt) c->bleScanWin = c->bleScanInt;
    c->bleMaxConn = clampi(getIntFromJson(o, "bleMaxConn", 3), 1, 4);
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

static void on_adv(const bf_adv_t *b, uint8_t n, void *user)
{
    (void)user;
    uint32_t t = now_ms();
    portENTER_CRITICAL(&s_mux);
    for (uint8_t i = 0; i < n; i++) {
        int slot = -1, oldest = 0;
        for (int k = 0; k < DEV_MAX; k++) {
            if (s_dev[k].addr == b[i].addr && s_dev[k].ts) { slot = k; break; }
            if (s_dev[k].ts < s_dev[oldest].ts) oldest = k;
        }
        if (slot < 0) slot = oldest;
        s_dev[slot].addr = b[i].addr; s_dev[slot].rssi = b[i].rssi; s_dev[slot].ts = t ? t : 1;
        s_dev_seen_total++;
    }
    portEXIT_CRITICAL(&s_mux);
}

static void log_heap(const char *tag)
{
    ESP_LOGI(TAG, "heap %s: free=%u min=%u largest=%u", tag,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void dbg_task(void *arg)
{
    (void)arg;
    uint32_t last = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        esphome_ble_proxy_stats_t st;
        esphome_ble_proxy_get_stats(&st);
        ESP_LOGI(TAG, "adv/s seen=%.1f accepted=%.1f (total seen=%u acc=%u drop rssi/dd/rate=%u/%u/%u)",
                 (st.filter.seen - last) / 10.0, 0.0, (unsigned)st.filter.seen, (unsigned)st.filter.accepted,
                 (unsigned)st.filter.dropped_rssi, (unsigned)st.filter.dropped_dedupe, (unsigned)st.filter.dropped_rate);
        last = st.filter.seen;
        log_heap("run");
    }
}

void ble_proxy_glue_start(void)
{
    if (!bleProxyCfg.bleEnbl) {
        // ESP32 reserves ~100 KB of DRAM for the BT controller whenever BT is linked; give it back when BLE is off
        // (irreversible until reboot, which is exactly what saving the BLE page does).
        log_heap("ble off, before release");
        esp_err_t e = esphome_ble_proxy_release_memory();
        ESP_LOGI(TAG, "BLE proxy disabled, bt mem release: %s", esp_err_to_name(e));
        log_heap("ble off, after release");
        return;
    }
    esphome_ble_proxy_cfg_t c = ESPHOME_BLE_PROXY_CFG_DEFAULT();
    c.scan_interval = bleProxyCfg.bleScanInt * 1000 / 625;
    c.scan_window = bleProxyCfg.bleScanWin * 1000 / 625;
    c.active = bleProxyCfg.bleMode == 1;
    c.filter.rssi_min = bleProxyCfg.bleRssiMin;
    c.filter.dedupe_ms = bleProxyCfg.bleDedupMs;
    c.filter.rate_max = bleProxyCfg.bleRateMax;
    c.filter.batch_ms = bleProxyCfg.bleBatchMs ? bleProxyCfg.bleBatchMs : 100;
    int n = bf_parse_list(bleProxyCfg.bleAllow, c.filter.allow, BF_MAX_LIST);
    c.filter.allow_n = n > 0 ? n : 0;
    n = bf_parse_list(bleProxyCfg.bleDeny, c.filter.deny, BF_MAX_LIST);
    c.filter.deny_n = n > 0 ? n : 0;
    c.on_adv = on_adv;
    log_heap("before start");
    esp_err_t e = esphome_ble_proxy_start(&c);
    log_heap("after start");
    if (e != ESP_OK) { ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(e)); return; }
    xTaskCreate(dbg_task, "bledbg", 3072, NULL, 3, NULL);
}

cJSON *ble_proxy_status_json(void)
{
    static uint32_t prev_seen, prev_ms;
    cJSON *o = cJSON_CreateObject();
    esphome_ble_proxy_stats_t st;
    esphome_ble_proxy_get_stats(&st);
    uint32_t t = now_ms(), dt = t - prev_ms;
    double rate = (dt > 0 && prev_ms) ? (st.filter.accepted - prev_seen) * 1000.0 / dt : 0;
    prev_seen = st.filter.accepted; prev_ms = t;
    if (rate < 0) rate = 0;
    cJSON_AddNumberToObject(o, "advRate", (int)(rate + 0.5));
    cJSON_AddNumberToObject(o, "advDropped", st.filter.seen - st.filter.accepted);
    cJSON_AddNumberToObject(o, "clients", 0);
    cJSON_AddNumberToObject(o, "connUsed", 0);
    cJSON_AddNumberToObject(o, "connMax", bleProxyCfg.bleMaxConn);
    cJSON_AddNumberToObject(o, "heapMin", (double)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(o, "heapFree", (double)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(o, "heapLargest", (double)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    cJSON *arr = cJSON_AddArrayToObject(o, "devices");
    dev_t_ copy[DEV_MAX];
    portENTER_CRITICAL(&s_mux);
    memcpy(copy, s_dev, sizeof copy);
    portEXIT_CRITICAL(&s_mux);
    for (int pass = 0; pass < DEV_MAX; pass++) { // newest first
        int best = -1;
        for (int k = 0; k < DEV_MAX; k++)
            if (copy[k].ts && (best < 0 || copy[k].ts > copy[best].ts)) best = k;
        if (best < 0) break;
        char mac[18];
        uint64_t a = copy[best].addr;
        snprintf(mac, sizeof mac, "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)(a >> 40) & 255, (unsigned)(a >> 32) & 255,
                 (unsigned)(a >> 24) & 255, (unsigned)(a >> 16) & 255, (unsigned)(a >> 8) & 255, (unsigned)a & 255);
        cJSON *d = cJSON_CreateObject();
        cJSON_AddStringToObject(d, "mac", mac);
        cJSON_AddStringToObject(d, "name", "");
        cJSON_AddNumberToObject(d, "rssi", copy[best].rssi);
        cJSON_AddNumberToObject(d, "age", (t - copy[best].ts) / 1000);
        cJSON_AddItemToArray(arr, d);
        copy[best].ts = 0;
    }
    return o;
}
