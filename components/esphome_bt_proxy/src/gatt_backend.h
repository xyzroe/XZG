/* GATT-client backend abstraction for the API server (MIT). Implemented by NimBLE (device) and a fake (host tests).
 * Single-threaded contract: every vtable call and every event callback happens on the API server thread
 * (the backend is driven by gatt_backend_t.poll(), called from api_server_poll). Results are ALWAYS delivered
 * asynchronously through gatt_events_t (never from inside the vtable call that started the operation).
 * Addresses are 48-bit MACs in a uint64 (MSB-first, like the wire). Status/error codes: 0 = ok, otherwise the
 * ESP gatt status number (133 generic, 132 busy, ...) as in BLE_PROXY_PROTOCOL.md section 4. */
#ifndef GATT_BACKEND_H
#define GATT_BACKEND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "api_msgs.h"
#ifdef __cplusplus
extern "C" {
#endif

#define GATT_MAX_CONN 4       /* hard upper bound of simultaneous links tracked by the server */
#define GATT_ERR_NOT_CONNECTED (-1)
#define GATT_ERR_BUSY 132
#define GATT_ERR_FAIL 133

/* Completion interface: backend -> server. All callbacks required (the server always fills them). */
typedef struct {
    void *ctx;
    /* connect attempt finished. status 0 -> connected with ATT mtu; else failed (no link). */
    void (*on_connected)(void *ctx, uint64_t addr, int status, uint16_t mtu);
    /* established link lost (NOT emitted after a server-initiated disconnect). */
    void (*on_disconnected)(void *ctx, uint64_t addr, int reason);
    /* one service of the discovered tree (call once per service, in order); svc is valid only during the call. */
    void (*on_services_chunk)(void *ctx, uint64_t addr, const api_gatt_service_t *svc);
    void (*on_services_done)(void *ctx, uint64_t addr, int status);
    /* read / read-descriptor finished */
    void (*on_read)(void *ctx, uint64_t addr, uint16_t handle, const uint8_t *data, size_t len);
    /* write (with response) / write-descriptor finished */
    void (*on_write)(void *ctx, uint64_t addr, uint16_t handle);
    /* notify enable/disable applied */
    void (*on_notify_set)(void *ctx, uint64_t addr, uint16_t handle);
    void (*on_notify_data)(void *ctx, uint64_t addr, uint16_t handle, const uint8_t *data, size_t len);
    /* any failed read/write/notify/services op; handle 0 for address-level ops */
    void (*on_error)(void *ctx, uint64_t addr, uint16_t handle, int err);
    void (*on_pairing)(void *ctx, uint64_t addr, bool paired, int err);
    void (*on_unpairing)(void *ctx, uint64_t addr, bool ok, int err);
    void (*on_clear_cache)(void *ctx, uint64_t addr, bool ok, int err);
} gatt_events_t;

/* Operation interface: server -> backend. A non-zero return means "not started" (no event will follow);
 * the server turns it into the matching error response. */
typedef struct {
    void *ctx;
    void (*set_events)(void *ctx, const gatt_events_t *ev);       /* copy it */
    unsigned (*limit)(void *ctx);                                  /* max simultaneous links (<= GATT_MAX_CONN) */
    int (*connect)(void *ctx, uint64_t addr, uint8_t addr_type, bool with_cache);
    void (*disconnect)(void *ctx, uint64_t addr);                  /* fire and forget, no event */
    int (*get_services)(void *ctx, uint64_t addr);                 /* -> chunks..., done */
    int (*read)(void *ctx, uint64_t addr, uint16_t handle, bool is_desc);
    int (*write)(void *ctx, uint64_t addr, uint16_t handle, const uint8_t *data, size_t len, bool response, bool is_desc);
    int (*notify)(void *ctx, uint64_t addr, uint16_t handle, bool enable);
    int (*pair)(void *ctx, uint64_t addr);
    int (*unpair)(void *ctx, uint64_t addr);
    int (*clear_cache)(void *ctx, uint64_t addr);
    void (*poll)(void *ctx, uint32_t now_ms);                      /* drive timers / queued completions */
} gatt_backend_t;

#ifdef __cplusplus
}
#endif
#endif
