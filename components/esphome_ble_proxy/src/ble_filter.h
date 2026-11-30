/* Pure-C BLE advertisement filter + batch accumulator (no IDF deps, host-testable). */
#ifndef BLE_FILTER_H
#define BLE_FILTER_H
#include <stdint.h>
#include <stdbool.h>

#define BF_MAX_LIST   16
#define BF_MAX_BATCH  16
#define BF_ADV_MAX    62
#define BF_DEDUPE_SETS 16
#define BF_DEDUPE_WAYS 4          /* 16 x 4 = 64 entries */
#define BF_MAC_INVALID UINT64_MAX

typedef struct {
    uint64_t addr;                /* 48-bit, as ESPHome sends it */
    int8_t   rssi;
    uint8_t  addr_type;
    uint8_t  len;                 /* <= 62 (adv + scan response) */
    uint8_t  data[BF_ADV_MAX];
} bf_adv_t;

typedef struct {
    int8_t   rssi_min;            /* drop if rssi < rssi_min */
    uint16_t dedupe_ms;           /* 0 = off */
    uint16_t rate_max;            /* adverts/s, 0 = unlimited */
    uint16_t batch_ms;
    uint8_t  batch_max;           /* 1..16 (0 -> 16) */
    uint8_t  allow_n, deny_n;
    uint64_t allow[BF_MAX_LIST];
    uint64_t deny[BF_MAX_LIST];
} bf_cfg_t;

typedef struct {
    uint32_t seen, accepted, dropped_rssi, dropped_dedupe, dropped_rate,
             dropped_list, dropped_overflow;
} bf_counters_t;

typedef struct { uint64_t addr; uint32_t hash, ts; bool used; } bf_dd_t;

typedef struct {
    bf_cfg_t cfg;
    bf_counters_t cnt;
    bf_dd_t dd[BF_DEDUPE_SETS * BF_DEDUPE_WAYS];
    uint32_t tokens_milli, rate_ts;   /* token bucket */
    bool rate_init;
    uint32_t now_ms;                  /* last time seen by bf_accept */
    uint32_t batch_first_ms;
    uint8_t batch_n;
    bf_adv_t batch[BF_MAX_BATCH];
} bf_ctx_t;

void bf_init(bf_ctx_t *c, const bf_cfg_t *cfg);
bool bf_accept(bf_ctx_t *c, const bf_adv_t *a, uint32_t now_ms);

/* Batch: call bf_batch_add right after bf_accept returned true (uses its timestamp).
 * Returns true when batch is full. Add to a full batch counts dropped_overflow. */
bool bf_batch_add(bf_ctx_t *c, const bf_adv_t *a);
bool bf_batch_due(const bf_ctx_t *c, uint32_t now_ms);
void bf_batch_take(const bf_ctx_t *c, const bf_adv_t **out, uint8_t *count);
void bf_batch_clear(bf_ctx_t *c);

/* "AA:BB:CC:DD:EE:FF" -> uint64, BF_MAC_INVALID on bad input. */
uint64_t bf_parse_mac(const char *s);
/* Comma/space separated MAC list -> out[max]; returns count, or -1 on any bad entry / overflow. */
int bf_parse_list(const char *s, uint64_t *out, int max);

#endif
