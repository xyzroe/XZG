/* ESPHome BLE proxy: service layer (config -> scanner + API server task + entities + mDNS). */
#include "esphome_bt_proxy.h"
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "api_server.h"
#include "ble_scan.h"
#include "entities.h"
#include "gatt_nimble.h"
#if CONFIG_ESPHOME_BT_PROXY_MDNS
#include "mdns.h"
#endif

static const char *TAG = "ble_proxy";

#define DEV_MAX 20
#define RING_N 16

typedef struct { uint64_t addr; int8_t rssi; uint32_t ts; } dev_slot_t;

static esphome_bt_proxy_config_t s_cfg;           /* string pointers point into s_str below */
static struct {
    char node[32], server_info[32], project_name[48], project_version[32], model[32], manufacturer[32], network[12];
    char friendly_name[32];
    char allow[201], deny[201], psk_b64[48];
    char mac[18], btmac[18];
    uint8_t mac_raw[6];
} s_str;
static uint8_t s_psk[32];
static bool s_has_psk, s_started, s_api_up;
static ble_scan_cfg_t s_scan_cfg;
static api_server_t *s_srv;
static api_server_cfg_t s_api_cfg; /* api_server_start() clears *s_srv before copying the cfg */
static entities_t s_ent;

static dev_slot_t s_dev[DEV_MAX];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bf_adv_t s_ring[RING_N];
static volatile uint8_t s_rh, s_rt; /* head = write, tail = read (guarded by s_mux) */
static float s_rate;
static uint32_t s_rate_prev, s_rate_ms;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void fmt_mac(char out[18], const uint8_t m[6])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

/* ---------------------------------------------------------------- helpers */
static void make_node_name(char *out, size_t cap, const char *in)
{
    size_t j = 0;
    for (; in && *in && j < cap - 1 && j < 31; in++) {
        char ch = *in;
        if (ch >= 'A' && ch <= 'Z') ch += 32;
        if (ch == '_' || ch == ' ') ch = '-';
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) continue;
        if (ch == '-' && j == 0) continue;
        out[j++] = ch;
    }
    while (j && out[j - 1] == '-') j--;
    out[j] = 0;
    if (!j) strlcpy(out, "esphome-ble-proxy", cap);
}

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* 44 characters ("=" padded) -> 32 bytes */
static bool decode_psk(const char *k, uint8_t out[32])
{
    if (strlen(k) != 44 || k[43] != '=') return false;
    uint8_t buf[33];
    int bi = 0;
    for (int i = 0; i < 44; i += 4) {
        int v[4], pad = 0;
        for (int j = 0; j < 4; j++) {
            if (k[i + j] == '=') { v[j] = 0; pad++; }
            else if ((v[j] = b64_val(k[i + j])) < 0) return false;
        }
        uint32_t x = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) | ((uint32_t)v[2] << 6) | (uint32_t)v[3];
        buf[bi++] = x >> 16;
        if (pad < 2) buf[bi++] = x >> 8;
        if (pad < 1) buf[bi++] = x;
    }
    if (bi != 32) return false;
    memcpy(out, buf, 32);
    return true;
}

static void log_heap(const char *tag)
{
    ESP_LOGI(TAG, "heap %s %u/%u/%u", tag, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

/* ---------------------------------------------------------------- scanner -> api task hand-over */
static void on_adv(const bf_adv_t *b, uint8_t n, void *user)
{
    (void)user;
    uint32_t t = now_ms();
    portENTER_CRITICAL(&s_mux);
    if (s_api_up)
        for (uint8_t i = 0; i < n; i++) {
            uint8_t nh = (s_rh + 1) % RING_N;
            if (nh == s_rt) continue;
            s_ring[s_rh] = b[i];
            s_rh = nh;
        }
    for (uint8_t i = 0; i < n; i++) {
        int slot = -1, oldest = 0;
        for (int k = 0; k < DEV_MAX; k++) {
            if (s_dev[k].addr == b[i].addr && s_dev[k].ts) { slot = k; break; }
            if (s_dev[k].ts < s_dev[oldest].ts) oldest = k;
        }
        if (slot < 0) slot = oldest;
        s_dev[slot].addr = b[i].addr;
        s_dev[slot].rssi = b[i].rssi;
        s_dev[slot].ts = t ? t : 1;
    }
    portEXIT_CRITICAL(&s_mux);
}

/* ---------------------------------------------------------------- API server callbacks */
static uint32_t cb_now(void *c) { (void)c; return now_ms(); }
static void cb_log(void *c, const char *m) { (void)c; ESP_LOGI(TAG, "api: %s", m); }
static bool cb_accept(void *c, int fd) { (void)c; return s_cfg.accept_cb(fd, s_cfg.accept_ctx); }
static bool e_scanning(void *c) { (void)c; return ble_scan_is_running(); }
static float e_rate(void *c) { (void)c; return s_rate; }
static uint32_t e_dropped(void *c)
{
    (void)c;
    ble_scan_stats_t st;
    ble_scan_get_stats(&st);
    return st.filter.seen - st.filter.accepted;
}
static uint32_t e_heap(void *c) { (void)c; return (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT); }
static uint32_t e_clients(void *c) { (void)c; return s_srv ? api_server_client_count(s_srv) : 0; }
static uint32_t e_conns(void *c) { (void)c; return gatt_nimble_used(); }
static int e_push(void *c, uint16_t id, const uint8_t *b, size_t n)
{
    (void)c;
    return s_srv ? api_server_push_state(s_srv, id, b, n) : 0;
}

/* start/stop of the scanner (API task context only) */
static void scanner_apply(bool on, int active)
{
    bool run = ble_scan_is_running();
    if (active >= 0 && (bool)active != s_scan_cfg.active) {
        s_scan_cfg.active = active;
        if (run) { ble_scan_stop(); run = false; on = true; }
    }
    if (on && !run) {
        esp_err_t e = ble_scan_start(&s_scan_cfg);
        if (e != ESP_OK) ESP_LOGE(TAG, "scan restart: %s", esp_err_to_name(e));
    } else if (!on && run) {
        ble_scan_stop();
    }
    if (s_srv) api_server_push_scanner_state(s_srv);
}

static void e_set_scanning(void *c, bool on) { (void)c; scanner_apply(on, -1); }
static void cb_set_mode(void *c, uint32_t mode)
{
    (void)c;
    ESP_LOGI(TAG, "set mode %u", (unsigned)mode);
    scanner_apply(ble_scan_is_running(), mode == 1);
}
static void cb_scanner_state(void *c, api_scanner_state_resp_t *o)
{
    (void)c;
    o->state = ble_scan_is_running() ? 2 : 0;
    o->mode = s_scan_cfg.active ? 1 : 0;
    o->configured_mode = s_cfg.active_scan ? 1 : 0;
}
static void cb_conn_free(void *c, api_conn_free_resp_t *o)
{
    (void)c;
    memset(o, 0, sizeof *o);
    unsigned lim = gatt_nimble_limit(), used = gatt_nimble_used();
    o->limit = lim;
    o->free = used < lim ? lim - used : 0;
}
static int cb_get_entity(void *c, size_t i, uint8_t *b, size_t cap, uint16_t *id) { (void)c; return entities_get_entity(&s_ent, i, b, cap, id); }
static int cb_get_state(void *c, size_t i, uint8_t *b, size_t cap, uint16_t *id) { (void)c; return entities_get_state(&s_ent, i, b, cap, id); }
static int cb_unhandled(void *c, uint16_t t, const uint8_t *b, size_t n) { (void)c; return entities_handle_msg(&s_ent, t, b, n); }

static void api_task(void *arg)
{
    (void)arg;
    bf_adv_t tmp[8];
    int rc;
    while ((rc = api_server_start(s_srv, &s_api_cfg)) < 0) { /* network may not be up yet */
        ESP_LOGW(TAG, "api start %d", rc);
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    ESP_LOGI(TAG, "ESPHome API on :%u name=%s %s", (unsigned)api_server_port(s_srv), s_str.node,
             s_has_psk ? "(Noise)" : "(plaintext)");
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
            ble_scan_stats_t st;
            ble_scan_get_stats(&st);
            if (s_rate_ms && st.filter.accepted >= s_rate_prev)
                s_rate = (st.filter.accepted - s_rate_prev) * 1000.0f / (t - s_rate_ms);
            else
                s_rate = 0;
            s_rate_prev = st.filter.accepted;
            s_rate_ms = t;
            last_rate = t;
        }
        entities_tick(&s_ent, t);
        if (t - last_log >= 10000) {
            last_log = t;
            ESP_LOGI(TAG, "api hwm=%u cl=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL), api_server_client_count(s_srv));
            log_heap("run");
        }
    }
}

/* ---------------------------------------------------------------- public API */
esp_err_t esphome_bt_proxy_start(const esphome_bt_proxy_config_t *cfg)
{
    if (!cfg) return ESP_ERR_INVALID_ARG;
    if (s_started) return ESP_ERR_INVALID_STATE;

    s_cfg = *cfg;
#define CPY(dst, src, def) strlcpy(s_str.dst, (src) && *(src) ? (src) : (def), sizeof s_str.dst)
    make_node_name(s_str.node, sizeof s_str.node, cfg->node_name);
    CPY(friendly_name, cfg->friendly_name, "");
    CPY(server_info, cfg->server_info, "ESPHome BLE proxy");
    CPY(project_name, cfg->project_name, "");
    CPY(project_version, cfg->project_version, "");
    CPY(model, cfg->model, "ESP32");
    CPY(manufacturer, cfg->manufacturer, "Espressif");
    CPY(network, cfg->network, "wifi");
    CPY(allow, cfg->allow, "");
    CPY(deny, cfg->deny, "");
    CPY(psk_b64, cfg->noise_psk_b64, "");
#undef CPY
    if (cfg->mac) memcpy(s_str.mac_raw, cfg->mac, 6);
    else esp_read_mac(s_str.mac_raw, ESP_MAC_WIFI_STA);
    fmt_mac(s_str.mac, s_str.mac_raw);
    uint8_t bt[6];
    esp_read_mac(bt, ESP_MAC_BT);
    fmt_mac(s_str.btmac, bt);

    s_has_psk = s_str.psk_b64[0] && decode_psk(s_str.psk_b64, s_psk);
    if (s_str.psk_b64[0] && !s_has_psk) ESP_LOGW(TAG, "noise key invalid, using plaintext");

    /* scanner */
    ble_scan_cfg_t sc = BLE_SCAN_CFG_DEFAULT();
    uint16_t si = cfg->scan_interval_ms ? cfg->scan_interval_ms : 100;
    uint16_t sw = cfg->scan_window_ms ? cfg->scan_window_ms : 50;
    if (sw > si) sw = si;
    sc.scan_interval = (uint32_t)si * 1000 / 625;
    sc.scan_window = (uint32_t)sw * 1000 / 625;
    sc.active = cfg->active_scan;
    sc.filter.rssi_min = cfg->rssi_min ? cfg->rssi_min : -127;
    sc.filter.dedupe_ms = cfg->dedupe_ms;
    sc.filter.rate_max = cfg->rate_max;
    sc.filter.batch_ms = cfg->batch_ms ? cfg->batch_ms : 100;
    int n = bf_parse_list(s_str.allow, sc.filter.allow, BF_MAX_LIST);
    sc.filter.allow_n = n > 0 ? n : 0;
    n = bf_parse_list(s_str.deny, sc.filter.deny, BF_MAX_LIST);
    sc.filter.deny_n = n > 0 ? n : 0;
    sc.on_adv = on_adv;
    s_scan_cfg = sc;

    s_srv = heap_caps_calloc(1, sizeof(api_server_t), MALLOC_CAP_8BIT);
    if (!s_srv) {
        ESP_LOGE(TAG, "api oom %u B", (unsigned)sizeof(api_server_t));
        return ESP_ERR_NO_MEM;
    }

    log_heap("before start");
    esp_err_t e = ble_scan_start(&s_scan_cfg);
    log_heap("after start");
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "scan start failed: %s", esp_err_to_name(e));
        heap_caps_free(s_srv);
        s_srv = NULL;
        return e;
    }

    api_server_cfg_t *c = &s_api_cfg;
    memset(c, 0, sizeof *c);
    uint8_t maxc = cfg->max_clients ? cfg->max_clients : 2;
    c->port = cfg->port ? cfg->port : 6053;
    c->max_clients = maxc < API_SERVER_MAX_CLIENTS ? maxc : API_SERVER_MAX_CLIENTS;
    c->name = s_str.node;
    c->friendly_name = s_str.friendly_name[0] ? s_str.friendly_name : NULL;
    c->server_info = s_str.server_info;
    c->mac_address = s_str.mac;
    c->bluetooth_mac_address = s_str.btmac;
    c->esphome_version = ESPHOME_BT_PROXY_API_VERSION;
    c->project_name = s_str.project_name;
    c->project_version = s_str.project_version;
    c->model = s_str.model;
    c->manufacturer = s_str.manufacturer;
    c->bluetooth_proxy_feature_flags = ESPHOME_BT_PROXY_DEFAULT_FEATURES;
    c->gatt = gatt_nimble_get(cfg->max_connections ? cfg->max_connections : 2);
    c->plat.now_ms = cb_now;
    c->plat.log = cb_log;
    if (s_cfg.accept_cb) c->plat.accept = cb_accept;
    c->cb.get_entity = cb_get_entity;
    c->cb.get_state = cb_get_state;
    c->cb.unhandled_msg = cb_unhandled;
    c->cb.scanner_set_mode = cb_set_mode;
    c->cb.scanner_get_state = cb_scanner_state;
    c->cb.conn_free = cb_conn_free;
    c->noise_psk = s_has_psk ? s_psk : NULL;

    entities_cfg_t ec = { .get_scanning = e_scanning, .set_scanning = e_set_scanning, .adverts_per_s = e_rate,
        .adverts_dropped = e_dropped, .active_connections = e_conns, .free_heap_bytes = e_heap, .clients = e_clients,
        .scanner_running = e_scanning, .now_ms = cb_now, .push = e_push };
    entities_init(&s_ent, &ec);

    uint32_t stack = CONFIG_ESPHOME_BT_PROXY_TASK_STACK + (s_has_psk ? 2048 : 0);
    if (xTaskCreate(api_task, "ble_proxy", stack, NULL, CONFIG_ESPHOME_BT_PROXY_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "api task failed");
        ble_scan_stop();
        heap_caps_free(s_srv);
        s_srv = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

bool esphome_bt_proxy_is_running(void) { return s_started; }

esp_err_t esphome_bt_proxy_release_memory(void)
{
    if (s_started) return ESP_ERR_INVALID_STATE;
    log_heap("release pre");
    esp_err_t e = ble_scan_release_memory();
    log_heap("release post");
    return e;
}

esp_err_t esphome_bt_proxy_mdns_register(void)
{
#if CONFIG_ESPHOME_BT_PROXY_MDNS
    if (!s_started) return ESP_OK;
    char mac[13];
    snprintf(mac, sizeof mac, "%02x%02x%02x%02x%02x%02x", s_str.mac_raw[0], s_str.mac_raw[1], s_str.mac_raw[2],
             s_str.mac_raw[3], s_str.mac_raw[4], s_str.mac_raw[5]);
    mdns_txt_item_t txt[] = {
        {"friendly_name", s_str.friendly_name[0] ? s_str.friendly_name : s_str.node}, {"version", ESPHOME_BT_PROXY_API_VERSION}, {"mac", mac},
        {"platform", "ESP32"}, {"board", "esp32dev"}, {"network", s_str.network},
        {"api_encryption", "Noise_NNpsk0_25519_ChaChaPoly_SHA256"},
    };
    size_t n = s_has_psk ? 7 : 6;
    esp_err_t e = mdns_service_add(s_str.node, "_esphomelib", "_tcp", s_api_cfg.port, txt, n);
    if (e == ESP_OK) ESP_LOGI(TAG, "mDNS _esphomelib._tcp :%u name=%s", (unsigned)s_api_cfg.port, s_str.node);
    return e;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void esphome_bt_proxy_get_status(esphome_bt_proxy_status_t *o)
{
    memset(o, 0, sizeof *o);
    ble_scan_stats_t st;
    ble_scan_get_stats(&st);
    o->scanning = ble_scan_is_running();
    o->adv_rate = (uint32_t)(s_rate + 0.5f);
    o->adv_seen = st.filter.seen;
    o->adv_dropped = st.filter.seen - st.filter.accepted;
    o->clients = s_srv ? api_server_client_count(s_srv) : 0;
    o->conn_used = s_started ? gatt_nimble_used() : 0;
    o->conn_max = s_started ? gatt_nimble_limit() : 0;
    o->heap_free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    o->heap_min = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    o->heap_largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
}

size_t esphome_bt_proxy_get_devices(esphome_bt_proxy_device_t *out, size_t max)
{
    dev_slot_t copy[DEV_MAX];
    portENTER_CRITICAL(&s_mux);
    memcpy(copy, s_dev, sizeof copy);
    portEXIT_CRITICAL(&s_mux);
    uint32_t t = now_ms();
    size_t cnt = 0;
    while (cnt < max) { /* newest first */
        int best = -1;
        for (int k = 0; k < DEV_MAX; k++)
            if (copy[k].ts && (best < 0 || copy[k].ts > copy[best].ts)) best = k;
        if (best < 0) break;
        for (int k = 0; k < 6; k++) out[cnt].mac[k] = (uint8_t)(copy[best].addr >> (40 - 8 * k));
        out[cnt].rssi = copy[best].rssi;
        out[cnt].age_ms = t - copy[best].ts;
        cnt++;
        copy[best].ts = 0;
    }
    return cnt;
}
