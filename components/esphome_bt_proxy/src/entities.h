/* Device entities exposed over the ESPHome API (MIT). Portable, no IDF headers.
 * Switch "BLE scanning"; sensors adverts/s, adverts dropped, active connections, uptime, free heap, clients;
 * diagnostic binary sensor "Scanner running". Key = FNV-1 32 of object_id (ESPHome rule). */
#ifndef ENTITIES_H
#define ENTITIES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ENT_SCANNING, ENT_ADV_RATE, ENT_ADV_DROPPED, ENT_CONNS, ENT_UPTIME, ENT_HEAP, ENT_CLIENTS, ENT_RUNNING, ENT_COUNT };

typedef struct {
    void *ctx;
    bool (*get_scanning)(void *ctx);                 /* required */
    void (*set_scanning)(void *ctx, bool on);        /* switch command */
    float (*adverts_per_s)(void *ctx);
    uint32_t (*adverts_dropped)(void *ctx);
    uint32_t (*active_connections)(void *ctx);
    uint32_t (*free_heap_bytes)(void *ctx);
    uint32_t (*clients)(void *ctx);
    bool (*scanner_running)(void *ctx);
    uint32_t (*now_ms)(void *ctx);                   /* required (uptime = now - start) */
    /* send one state frame to every SubscribeStates client (api_server_push_state); returns 0 ok */
    int (*push)(void *ctx, uint16_t msg_id, const uint8_t *body, size_t len);
    uint32_t period_ms;                              /* 0 -> 5000 */
} entities_cfg_t;

typedef struct {
    entities_cfg_t cfg;
    uint32_t start_ms, last_push_ms;
    bool have_last;
    float last[ENT_COUNT];
} entities_t;

uint32_t entities_key(const char *object_id);        /* fnv1 */
void entities_init(entities_t *e, const entities_cfg_t *cfg);
/* api_server_cb_t.get_entity / get_state compatible (ctx = entities_t*) */
int entities_get_entity(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *msg_id);
int entities_get_state(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *msg_id);
/* Handles SwitchCommandRequest (msg 33). Returns 1 if consumed. Use as api_server unhandled-msg hook. */
int entities_handle_msg(void *ctx, uint16_t msg_id, const uint8_t *body, size_t len);
/* Call often: pushes changed states immediately and all states every period. */
void entities_tick(entities_t *e, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
