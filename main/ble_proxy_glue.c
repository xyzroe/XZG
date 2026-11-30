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
#include "esp_mac.h"
#include "mdns.h"
#include "lwip/sockets.h"
#include "api_server.h"
#include "gatt_nimble.h"
#include "entities.h"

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

#define RING_N 16
static bf_adv_t s_ring[RING_N];
static volatile uint8_t s_rh, s_rt; // head = write, tail = read (guarded by s_mux)
static uint32_t s_ring_drop;
static volatile bool s_api_up;

static void on_adv(const bf_adv_t *b, uint8_t n, void *user)
{
    (void)user;
    uint32_t t = now_ms();
    portENTER_CRITICAL(&s_mux);
    if (s_api_up)
        for (uint8_t i = 0; i < n; i++) {
            uint8_t nh = (s_rh + 1) % RING_N;
            if (nh == s_rt) { s_ring_drop++; continue; }
            s_ring[s_rh] = b[i]; s_rh = nh;
        }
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

__attribute__((unused)) static void dbg_task(void *arg)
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

// ---------------------------------------------------------------- ESPHome native API server
static esphome_ble_proxy_cfg_t s_scan_cfg;
static api_server_t *s_srv;
static api_server_cfg_t s_api_cfg; // api_server_start() clears *s_srv before copying the cfg
static entities_t s_ent;
static char s_node[32], s_mac[18], s_btmac[18];
static uint8_t s_psk[32];
static bool s_has_psk;
static uint32_t s_rate_prev, s_rate_ms;
static float s_rate;

static uint32_t cb_now(void *c) { (void)c; return now_ms(); }
static void cb_log(void *c, const char *m) { (void)c; ESP_LOGI(TAG, "api: %s", m); }

static void make_node_name(char *out, size_t cap, const char *in)
{
    size_t j = 0;
    for (; *in && j < cap - 1 && j < 31; in++) {
        char ch = *in;
        if (ch >= 'A' && ch <= 'Z') ch += 32;
        if (ch == '_' || ch == ' ') ch = '-';
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) continue;
        if (ch == '-' && j == 0) continue;
        out[j++] = ch;
    }
    while (j && out[j - 1] == '-') j--;
    out[j] = 0;
    if (!j) strlcpy(out, "xzg-ble", cap);
}

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

static bool decode_psk(const char *k, uint8_t out[32])
{
    if (strlen(k) != 44 || k[43] != '=') return false;
    uint8_t buf[33]; int bi = 0;
    for (int i = 0; i < 44; i += 4) {
        int v[4], pad = 0;
        for (int j = 0; j < 4; j++) { if (k[i + j] == '=') { v[j] = 0; pad++; } else if ((v[j] = b64_val(k[i + j])) < 0) return false; }
        uint32_t x = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
        buf[bi++] = x >> 16; if (pad < 2) buf[bi++] = x >> 8; if (pad < 1) buf[bi++] = x;
    }
    if (bi != 32) return false;
    memcpy(out, buf, 32);
    return true;
}

static bool e_scanning(void *c) { (void)c; return esphome_ble_proxy_is_running(); }
static float e_rate(void *c) { (void)c; return s_rate; }
static uint32_t e_dropped(void *c) { (void)c; esphome_ble_proxy_stats_t st; esphome_ble_proxy_get_stats(&st); return st.filter.seen - st.filter.accepted; }
static uint32_t e_heap(void *c) { (void)c; return (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT); }
static uint32_t e_clients(void *c) { (void)c; return s_srv ? api_server_client_count(s_srv) : 0; }
static int e_push(void *c, uint16_t id, const uint8_t *b, size_t n) { (void)c; return s_srv ? api_server_push_state(s_srv, id, b, n) : 0; }

// start/stop of the scanner (API task context only)
static void scanner_apply(bool on, int active)
{
    bool run = esphome_ble_proxy_is_running();
    if (active >= 0 && (bool)active != s_scan_cfg.active) {
        s_scan_cfg.active = active;
        if (run) { esphome_ble_proxy_stop(); run = false; on = true; }
    }
    if (on && !run) { esp_err_t e = esphome_ble_proxy_start(&s_scan_cfg); if (e != ESP_OK) ESP_LOGE(TAG, "scan restart: %s", esp_err_to_name(e)); }
    else if (!on && run) esphome_ble_proxy_stop();
    if (s_srv) api_server_push_scanner_state(s_srv);
}

static void e_set_scanning(void *c, bool on) { (void)c; scanner_apply(on, -1); }
static void cb_set_mode(void *c, uint32_t mode) { (void)c; ESP_LOGI(TAG, "set mode %u", (unsigned)mode); scanner_apply(esphome_ble_proxy_is_running() || true, mode == 1); }
static void cb_scanner_state(void *c, api_scanner_state_resp_t *o)
{
    (void)c;
    o->state = esphome_ble_proxy_is_running() ? 2 : 0;
    o->mode = s_scan_cfg.active ? 1 : 0;
    o->configured_mode = bleProxyCfg.bleMode;
}
static void cb_conn_free(void *c, api_conn_free_resp_t *o)
{
    (void)c; memset(o, 0, sizeof *o);
    unsigned lim = gatt_nimble_limit(), used = gatt_nimble_used();
    o->limit = lim; o->free = used < lim ? lim - used : 0;
}
static uint32_t e_conns(void *c) { (void)c; return gatt_nimble_used(); }
static int cb_get_entity(void *c, size_t i, uint8_t *b, size_t cap, uint16_t *id) { (void)c; return entities_get_entity(&s_ent, i, b, cap, id); }
static int cb_get_state(void *c, size_t i, uint8_t *b, size_t cap, uint16_t *id) { (void)c; return entities_get_state(&s_ent, i, b, cap, id); }
static int cb_unhandled(void *c, uint16_t t, const uint8_t *b, size_t n) { (void)c; return entities_handle_msg(&s_ent, t, b, n); }

static void api_task(void *arg)
{
    (void)arg;
    bf_adv_t tmp[8];
    int rc;
    while ((rc = api_server_start(s_srv, &s_api_cfg)) < 0) { // network may not be up yet
        ESP_LOGW(TAG, "api start %d, retry", rc);
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    ESP_LOGI(TAG, "ESPHome API on :%u name=%s %s", (unsigned)api_server_port(s_srv), s_node, s_has_psk ? "(Noise)" : "(plaintext)");
    log_heap("api started");
    s_api_up = true;
    uint32_t last_rate = now_ms(), last_log = last_rate;
    for (;;) {
        api_server_poll(s_srv, 40);
        for (;;) {
            uint8_t n = 0;
            portENTER_CRITICAL(&s_mux);
            while (n < 8 && s_rt != s_rh) { tmp[n++] = s_ring[s_rt]; s_rt = (s_rt + 1) % RING_N; }
            portEXIT_CRITICAL(&s_mux);
            if (!n) break;
            api_server_push_raw_adverts(s_srv, tmp, n);
        }
        uint32_t t = now_ms();
        if (t - last_rate >= 2000) {
            esphome_ble_proxy_stats_t st;
            esphome_ble_proxy_get_stats(&st);
            if (s_rate_ms && st.filter.accepted >= s_rate_prev) s_rate = (st.filter.accepted - s_rate_prev) * 1000.0f / (t - s_rate_ms);
            else s_rate = 0;
            if (s_rate < 0) s_rate = 0;
            s_rate_prev = st.filter.accepted; s_rate_ms = t; last_rate = t;
        }
        entities_tick(&s_ent, t);
        if (t - last_log >= 10000) {
            last_log = t;
            ESP_LOGI(TAG, "api stack hwm=%u B, clients=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL), api_server_client_count(s_srv));
            log_heap("run");
        }
    }
}

static void api_glue_start(void)
{
    uint8_t m[6];
    s_srv = heap_caps_calloc(1, sizeof(api_server_t), MALLOC_CAP_8BIT);
    if (!s_srv) { ESP_LOGE(TAG, "api: no memory for %u B", (unsigned)sizeof(api_server_t)); return; }
    ESP_LOGI(TAG, "api_server_t = %u B", (unsigned)sizeof(api_server_t));
    esp_read_mac(m, ESP_MAC_ETH);
    snprintf(s_mac, sizeof s_mac, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    esp_read_mac(m, ESP_MAC_BT);
    snprintf(s_btmac, sizeof s_btmac, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    make_node_name(s_node, sizeof s_node, bleProxyCfg.bleName);
    s_has_psk = bleProxyCfg.bleKey[0] && decode_psk(bleProxyCfg.bleKey, s_psk);
    if (bleProxyCfg.bleKey[0] && !s_has_psk) ESP_LOGW(TAG, "bleKey is not base64 of 32 bytes, using plaintext");

    api_server_cfg_t *c = &s_api_cfg;
    c->port = 6053;
    c->max_clients = bleProxyCfg.bleMaxCli < API_SERVER_MAX_CLIENTS ? bleProxyCfg.bleMaxCli : API_SERVER_MAX_CLIENTS;
    c->name = s_node; c->server_info = "XZG BLE proxy"; c->mac_address = s_mac; c->bluetooth_mac_address = s_btmac;
    c->esphome_version = "2025.10.0"; c->model = "XZG"; c->manufacturer = "xyzroe";
    c->bluetooth_proxy_feature_flags = 0x01 | 0x02 | 0x04 | 0x20 | 0x40; // passive scan, active connections, remote caching (client-side cache; aioesphomeapi requires it), raw adverts, scanner state/mode (pairing/cache: not implemented)
    c->gatt = gatt_nimble_get(bleProxyCfg.bleMaxConn);
    c->plat.now_ms = cb_now; c->plat.log = cb_log;
    c->cb.get_entity = cb_get_entity; c->cb.get_state = cb_get_state; c->cb.unhandled_msg = cb_unhandled;
    c->cb.scanner_set_mode = cb_set_mode; c->cb.scanner_get_state = cb_scanner_state; c->cb.conn_free = cb_conn_free;
    c->noise_psk = s_has_psk ? s_psk : NULL;

    entities_cfg_t ec = { .get_scanning = e_scanning, .set_scanning = e_set_scanning, .adverts_per_s = e_rate,
        .adverts_dropped = e_dropped, .active_connections = e_conns, .free_heap_bytes = e_heap, .clients = e_clients,
        .scanner_running = e_scanning, .now_ms = cb_now, .push = e_push };
    entities_init(&s_ent, &ec);
    if (xTaskCreate(api_task, "bleapi", s_has_psk ? 9216 : 7168, NULL, 4, NULL) != pdPASS) ESP_LOGE(TAG, "api task failed");
}

// _esphomelib._tcp so Home Assistant discovers the proxy; net_mdns_start() calls this after mdns_init()
void ble_proxy_glue_mdns(void)
{
    if (!bleProxyCfg.bleEnbl || !s_srv) return;
    char mac[13], mlow[13];
    uint8_t m[6];
    esp_read_mac(m, ESP_MAC_ETH);
    snprintf(mlow, sizeof mlow, "%02x%02x%02x%02x%02x%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    strcpy(mac, mlow);
    mdns_txt_item_t txt[] = {
        {"friendly_name", s_node}, {"version", "2025.10.0"}, {"mac", mac}, {"platform", "ESP32"},
        {"board", "esp32dev"}, {"network", "ethernet"}, {"api_encryption", "Noise_NNpsk0_25519_ChaChaPoly_SHA256"},
    };
    size_t n = s_has_psk ? 7 : 6;
    mdns_service_add(s_node, "_esphomelib", "_tcp", 6053, txt, n);
    ESP_LOGI(TAG, "mDNS _esphomelib._tcp :6053 name=%s", s_node);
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
    s_scan_cfg = c;
    log_heap("before start");
    esp_err_t e = esphome_ble_proxy_start(&c);
    log_heap("after start");
    if (e != ESP_OK) { ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(e)); return; }
    api_glue_start();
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
    cJSON_AddNumberToObject(o, "clients", s_srv ? (double)api_server_client_count(s_srv) : 0);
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
