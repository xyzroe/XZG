#include "esphome_ble_proxy.h"
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_bt.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
void ble_store_config_init(void);
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
void ble_store_config_init(void);
#include "gatt_nimble.h"

static const char *TAG = "ble_scan";

static bf_ctx_t s_bf;
static esphome_ble_proxy_cfg_t s_cfg;
static esphome_ble_proxy_stats_t s_st;
static volatile bool s_running, s_synced;
static SemaphoreHandle_t s_sync_sem;
static uint8_t s_own_addr_type;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void flush(void)
{
    const bf_adv_t *b; uint8_t n;
    bf_batch_take(&s_bf, &b, &n);
    if (n && s_cfg.on_adv) { s_st.batches++; s_cfg.on_adv(b, n, s_cfg.user); }
    bf_batch_clear(&s_bf);
}

static void on_disc(const struct ble_gap_disc_desc *d)
{
    bf_adv_t a = {0};
    uint64_t m = 0;
    for (int i = 5; i >= 0; i--) m = (m << 8) | d->addr.val[i];   /* val[] is LSB first */
    a.addr = m;
    a.rssi = d->rssi;
    a.addr_type = d->addr.type;
    a.len = d->length_data > BF_ADV_MAX ? BF_ADV_MAX : d->length_data;
    if (a.len) memcpy(a.data, d->data, a.len);
    uint32_t t = now_ms();
    if (bf_accept(&s_bf, &a, t) && bf_batch_add(&s_bf, &a)) flush();
    else if (bf_batch_due(&s_bf, t)) flush();
}

static int gap_cb(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC:
        on_disc(&ev->disc);
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        break;
    default:
        break;
    }
    return 0;
}

static int start_scan(void)
{
    struct ble_gap_disc_params p = {0};
    p.itvl = s_cfg.scan_interval ? s_cfg.scan_interval : 0x60;
    p.window = s_cfg.scan_window ? s_cfg.scan_window : 0x30;
    p.passive = !s_cfg.active;
    p.filter_duplicates = 0;          /* duplicates allowed; dedupe is done by bf_accept */
    return ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &p, gap_cb, NULL);
}

static void on_sync(void)
{
    int rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc) { s_st.last_err = rc; ESP_LOGE(TAG, "id_infer %d", rc); }
    s_synced = true;
    rc = start_scan();
    if (rc) { s_st.last_err = rc; ESP_LOGE(TAG, "disc %d", rc); }
    xSemaphoreGive(s_sync_sem);
}

static void on_reset(int reason) { s_st.restarts++; s_st.last_err = reason; ESP_LOGW(TAG, "reset %d", reason); }

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t esphome_ble_proxy_start(const esphome_ble_proxy_cfg_t *cfg)
{
    if (s_running) return ESP_ERR_INVALID_STATE;
    if (!cfg) return ESP_ERR_INVALID_ARG;
    s_cfg = *cfg;
    memset(&s_st, 0, sizeof s_st);
    bf_init(&s_bf, &s_cfg.filter);
    s_synced = false;
    if (!s_sync_sem) s_sync_sem = xSemaphoreCreateBinary();

    /* BLE-only: the classic-BT static RAM (~40 KB on ESP32) is otherwise reserved for good. Idempotent. */
    esp_err_t e = esp_bt_mem_release(ESP_BT_MODE_CLASSIC_BT);
    if (e != ESP_OK) ESP_LOGW(TAG, "classic bt mem release: %s", esp_err_to_name(e));
    e = nimble_port_init();
    if (e != ESP_OK) { ESP_LOGE(TAG, "nimble_port_init %s", esp_err_to_name(e)); return e; }
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;   /* Just Works */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(host_task);
    s_running = true;
    if (xSemaphoreTake(s_sync_sem, pdMS_TO_TICKS(5000)) != pdTRUE) {
        ESP_LOGE(TAG, "host sync timeout");
        esphome_ble_proxy_stop();
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t esphome_ble_proxy_stop(void)
{
    if (!s_running) return ESP_ERR_INVALID_STATE;
    if (s_synced) ble_gap_disc_cancel();
    s_running = false; s_synced = false;
    int rc = nimble_port_stop();
    if (rc != 0) ESP_LOGW(TAG, "nimble_port_stop %d", rc);
    return nimble_port_deinit();   /* host+controller heap freed; restart is possible */
}

esp_err_t esphome_ble_proxy_release_memory(void)
{
    if (s_running) return ESP_ERR_INVALID_STATE;
    return esp_bt_mem_release(ESP_BT_MODE_BTDM);  /* BLE+classic static RAM, irreversible until reboot */
}

bool esphome_ble_proxy_is_running(void) { return s_running; }

void esphome_ble_proxy_get_stats(esphome_ble_proxy_stats_t *out)
{
    *out = s_st;
    out->filter = s_bf.cnt;
}

/* Host task only: pause/resume the scan around a connect attempt (NimBLE refuses to connect while scanning). */
static bool s_paused;
void esphome_ble_scan_pause(void)
{
    if (!s_running || !s_synced) return;
    if (ble_gap_disc_active()) { ble_gap_disc_cancel(); s_paused = true; }
}
void esphome_ble_scan_resume(void)
{
    if (!s_paused) return;
    s_paused = false;
    if (!s_running || !s_synced) return;
    int rc = start_scan();
    if (rc && rc != BLE_HS_EALREADY) { s_st.last_err = rc; ESP_LOGE(TAG, "scan resume %d", rc); }
}
