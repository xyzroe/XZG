/* NimBLE observer (internal to the component). */
#ifndef BLE_SCAN_H
#define BLE_SCAN_H
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "ble_filter.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Called from the NimBLE host task with a batch (valid only during the call; do not block). */
typedef void (*ble_scan_on_adv_t)(const bf_adv_t *batch, uint8_t count, void *user);

typedef struct {
    uint16_t scan_interval;   /* 0.625 ms units, 0 -> 0x0060 (60 ms) */
    uint16_t scan_window;     /* 0.625 ms units, 0 -> 0x0030 (30 ms) */
    bool     active;          /* active scan (scan responses) */
    bf_cfg_t filter;          /* rssi_min, dedupe, rate, batch, allow/deny */
    ble_scan_on_adv_t on_adv;
    void    *user;
} ble_scan_cfg_t;

typedef struct {
    bf_counters_t filter;
    uint32_t batches;
    uint32_t restarts;
    uint32_t last_err;
} ble_scan_stats_t;

#define BLE_SCAN_CFG_DEFAULT() { \
    .scan_interval = 0x60, .scan_window = 0x30, .active = false, \
    .filter = { .rssi_min = -127, .batch_ms = 100, .batch_max = 16 }, \
    .on_adv = NULL, .user = NULL }

/* Starts the NimBLE host (idempotent) and the scan. */
esp_err_t ble_scan_start(const ble_scan_cfg_t *cfg);
/* Stops the scan and the host (restartable). */
esp_err_t ble_scan_stop(void);
/* Permanently frees BT static RAM (cannot start again until reboot). Only when stopped. */
esp_err_t ble_scan_release_memory(void);
bool      ble_scan_is_running(void);
void      ble_scan_get_stats(ble_scan_stats_t *out);

#ifdef __cplusplus
}
#endif
#endif
