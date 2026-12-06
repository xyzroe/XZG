/* ESPHome native API server state machine (plaintext), MIT.
 * Portable: BSD sockets + poll(); no IDF headers. Single-threaded: drive api_server_poll()
 * and api_server_push_*() from the SAME thread/task. Never blocks on a slow client. */
#ifndef API_SERVER_H
#define API_SERVER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "api_msgs.h"
#include "ble_filter.h"
#include "frame.h"
#include "gatt_backend.h"
#include "noise.h"
#ifdef __cplusplus
extern "C" {
#endif

#ifndef API_SERVER_MAX_CLIENTS
#define API_SERVER_MAX_CLIENTS 4
#endif
#ifndef API_SERVER_TX_CAP
#define API_SERVER_TX_CAP 8192   /* bytes of tx queue per client */
#endif
#ifndef API_SERVER_HS_TIMEOUT_MS
#define API_SERVER_HS_TIMEOUT_MS 5000 /* Noise: hello+handshake must finish within this */
#endif
#ifndef API_SERVER_RX_BODY_MAX
#define API_SERVER_RX_BODY_MAX 512
#endif

typedef struct {
    uint32_t (*now_ms)(void *ctx);                 /* required, monotonic */
    void (*log)(void *ctx, const char *msg);       /* optional */
    bool (*accept)(void *ctx, int fd);             /* optional: return false to drop a just-accepted connection */
    void *ctx;
} api_platform_t;

typedef struct {
    /* All callbacks optional; ctx is api_server_cfg_t.cb_ctx. */
    /* Entity i: encode a ListEntities*Response into buf, set *msg_id; return length, <0 = no more. */
    int (*get_entity)(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *msg_id);
    /* Entity state i for SubscribeStates, same contract. */
    int (*get_state)(void *ctx, size_t idx, uint8_t *buf, size_t cap, uint16_t *msg_id);
    void (*scanner_set_mode)(void *ctx, uint32_t mode);
    void (*scanner_get_state)(void *ctx, api_scanner_state_resp_t *out);
    void (*conn_free)(void *ctx, api_conn_free_resp_t *out);
    /* number of raw-advert subscribers changed */
    void (*adv_subscribers_changed)(void *ctx, unsigned n);
    /* message type the server does not know (e.g. SwitchCommandRequest); return nonzero if consumed */
    int (*unhandled_msg)(void *ctx, uint16_t type, const uint8_t *body, size_t len);
} api_server_cb_t;

typedef struct {
    uint16_t port;                 /* 0 -> 6053; use port 0 + api_server_port() for ephemeral: set ephemeral=true */
    bool ephemeral;
    uint8_t max_clients;           /* 0 -> API_SERVER_MAX_CLIENTS */
    uint32_t client_timeout_ms;    /* drop silent clients; 0 -> 90000 */
    const char *name, *server_info, *mac_address, *esphome_version, *model, *manufacturer, *project_name, *project_version;
    const char *friendly_name;     /* shown as the device name in Home Assistant; NULL -> name */
    uint32_t bluetooth_proxy_feature_flags;
    const char *bluetooth_mac_address;
    api_platform_t plat;
    api_server_cb_t cb;
    void *cb_ctx;
    const uint8_t *noise_psk;      /* 32 bytes -> Noise-only server; NULL -> plaintext-only (like ESPHome) */
    const gatt_backend_t *gatt;    /* NULL -> no remote connections (GATT requests get error responses) */
    const noise_crypto_t *noise_crypto; /* NULL -> build default (PSA, else OpenSSL host backend) */
} api_server_cfg_t;

typedef struct {
    uint32_t accepted, rejected, closed, timeouts, rx_frames, unknown_msgs, proto_errors;
    uint32_t adv_batches_sent, adv_batches_dropped, advs_sent, advs_dropped, tx_overflow_closed;
} api_server_stats_t;

typedef struct {
    int fd;
    bool used, hello, closing, sub_adv, sub_raw, sub_conn_free, sub_states;
    uint32_t last_rx_ms, start_ms;
    uint8_t ns;                    /* Noise state: 0 first byte, 1 wait client hello, 2 wait handshake, 3 data */
    uint16_t nhave;                /* bytes in nbuf */
    noise_t noise;
    uint8_t nbuf[3 + 4 + API_SERVER_RX_BODY_MAX + NOISE_TAG_LEN];
    frame_rx_t rx;
    uint8_t rx_buf[API_SERVER_RX_BODY_MAX];
    uint32_t tx_head, tx_len;
    uint8_t tx[API_SERVER_TX_CAP];
} api_client_t;

typedef struct {
    uint64_t addr;
    int8_t owner;                  /* client slot index, -1 = free entry */
    bool connected;
    uint16_t mtu;
} api_gconn_t;

typedef struct {
    api_server_cfg_t cfg;
    gatt_events_t gev;
    api_gconn_t gconn[GATT_MAX_CONN];
    int8_t misc_client;            /* requester of the last unconnected unpair/clear-cache */
    int listen_fd;
    uint16_t port;
    api_server_stats_t stats;
    api_client_t clients[API_SERVER_MAX_CLIENTS];
} api_server_t;   /* large (~40 KB): allocate statically or on heap */

/* Returns 0 on success, <0 on error (socket/bind/listen). */
int api_server_start(api_server_t *s, const api_server_cfg_t *cfg);
void api_server_stop(api_server_t *s);
uint16_t api_server_port(const api_server_t *s);
/* Wait up to timeout_ms for I/O and handle everything ready. Returns number of active clients. */
int api_server_poll(api_server_t *s, int timeout_ms);
/* Encode and queue to subscribed (raw) clients; drops (counter) when a client queue is full. Returns clients served. */
int api_server_push_raw_adverts(api_server_t *s, const bf_adv_t *adv, unsigned n);
/* Send BluetoothScannerStateResponse / ConnectionsFree to relevant clients (after state changes). */
void api_server_push_scanner_state(api_server_t *s);
void api_server_push_conn_free(api_server_t *s);
/* queue one frame to every SubscribeStates client (drop if its queue is full). Returns clients served. */
int api_server_push_state(api_server_t *s, uint16_t type, const uint8_t *body, size_t len);
#define API_SERVER_HAS_ENTITY_HOOKS 1
unsigned api_server_adv_subscribers(const api_server_t *s);
unsigned api_server_client_count(const api_server_t *s);
const api_server_stats_t *api_server_stats(const api_server_t *s);

#ifdef __cplusplus
}
#endif
#endif
