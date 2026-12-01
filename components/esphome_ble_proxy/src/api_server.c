/* ESPHome native API server (plaintext or Noise). See api_server.h. */
#include "api_server.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#if defined(ESP_PLATFORM)
#include "lwip/sockets.h"
#else
#include <poll.h>
#endif
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static uint32_t now(api_server_t *s) { return s->cfg.plat.now_ms(s->cfg.plat.ctx); }

static void logf_(api_server_t *s, const char *fmt, int a, int b) {
    if (!s->cfg.plat.log) return;
    char m[96];
    snprintf(m, sizeof m, fmt, a, b);
    s->cfg.plat.log(s->cfg.plat.ctx, m);
}

static void set_nb(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void cstr(char *dst, size_t n, const char *src) {
    if (src) snprintf(dst, n, "%s", src); else dst[0] = 0;
}

static void gatt_attach(api_server_t *s);
static void gatt_release_client(api_server_t *s, int idx);

int api_server_start(api_server_t *s, const api_server_cfg_t *cfg) {
    memset(s, 0, sizeof *s);
    s->cfg = *cfg;
    if (!s->cfg.plat.now_ms) return -1;
    if (s->cfg.noise_psk && !s->cfg.noise_crypto) {
#if defined(NOISE_BACKEND_PSA)
        s->cfg.noise_crypto = &noise_crypto_psa;
#elif defined(NOISE_BACKEND_OPENSSL)
        s->cfg.noise_crypto = &noise_crypto_openssl;
#else
        return -1;
#endif
    }
    if (!s->cfg.max_clients || s->cfg.max_clients > API_SERVER_MAX_CLIENTS) s->cfg.max_clients = API_SERVER_MAX_CLIENTS;
    if (!s->cfg.client_timeout_ms) s->cfg.client_timeout_ms = 90000;
    uint16_t port = s->cfg.ephemeral ? 0 : (s->cfg.port ? s->cfg.port : 6053);
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) { s->clients[i].fd = -1; }
    for (int i = 0; i < GATT_MAX_CONN; i++) s->gconn[i].owner = -1;
    s->misc_client = -1;
    gatt_attach(s);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -2;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0 || listen(fd, 4) < 0) { close(fd); return -3; }
    socklen_t l = sizeof a;
    getsockname(fd, (struct sockaddr *)&a, &l);
    s->port = ntohs(a.sin_port);
    set_nb(fd);
    s->listen_fd = fd;
    return 0;
}

static void client_close(api_server_t *s, api_client_t *c) {
    if (!c->used) return;
    bool was = c->sub_raw;
    close(c->fd);
    c->fd = -1;
    c->used = false;
    gatt_release_client(s, (int)(c - s->clients));
    s->stats.closed++;
    if (was && s->cfg.cb.adv_subscribers_changed) s->cfg.cb.adv_subscribers_changed(s->cfg.cb_ctx, api_server_adv_subscribers(s));
}

void api_server_stop(api_server_t *s) {
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) client_close(s, &s->clients[i]);
    if (s->listen_fd > 0) close(s->listen_fd);
    s->listen_fd = -1;
}

uint16_t api_server_port(const api_server_t *s) { return s->port; }
const api_server_stats_t *api_server_stats(const api_server_t *s) { return &s->stats; }

unsigned api_server_client_count(const api_server_t *s) {
    unsigned n = 0;
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) n += s->clients[i].used;
    return n;
}
unsigned api_server_adv_subscribers(const api_server_t *s) {
    unsigned n = 0;
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) n += s->clients[i].used && s->clients[i].sub_raw;
    return n;
}

/* ---- tx queue ---- */
static void tx_flush(api_server_t *s, api_client_t *c) {
    while (c->tx_len) {
        uint32_t chunk = API_SERVER_TX_CAP - c->tx_head;
        if (chunk > c->tx_len) chunk = c->tx_len;
        ssize_t r = send(c->fd, c->tx + c->tx_head, chunk, MSG_NOSIGNAL);
        if (r < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
            c->closing = true; c->tx_len = 0; return;
        }
        if (r == 0) return;
        c->tx_head = (c->tx_head + (uint32_t)r) % API_SERVER_TX_CAP;
        c->tx_len -= (uint32_t)r;
    }
    (void)s;
}

/* queue raw bytes (one whole wire frame) or nothing. Returns false if it did not fit. */
static bool tx_raw(api_server_t *s, api_client_t *c, const uint8_t *tmp, size_t n) {
    if (API_SERVER_TX_CAP - c->tx_len < n) { tx_flush(s, c); if (API_SERVER_TX_CAP - c->tx_len < n) return false; }
    uint32_t tail = (c->tx_head + c->tx_len) % API_SERVER_TX_CAP;
    uint32_t first = API_SERVER_TX_CAP - tail;
    if (first > n) first = (uint32_t)n;
    memcpy(c->tx + tail, tmp, first);
    memcpy(c->tx, tmp + first, n - first);
    c->tx_len += (uint32_t)n;
    return true;
}

/* queue a whole frame (plain or Noise-encrypted) or nothing. The Noise nonce is consumed only when queued. */
static bool tx_frame(api_server_t *s, api_client_t *c, uint16_t type, const uint8_t *body, size_t len) {
    if (s->cfg.noise_psk) {
        uint8_t tmp[3 + 4 + NOISE_MAX_BODY + NOISE_TAG_LEN];
        if (c->ns != 3 || len > NOISE_MAX_BODY) return false;
        size_t need = 3 + 4 + len + NOISE_TAG_LEN;
        if (API_SERVER_TX_CAP - c->tx_len < need) { tx_flush(s, c); if (API_SERVER_TX_CAP - c->tx_len < need) return false; }
        int n = noise_encrypt_frame(&c->noise, type, body, len, tmp, sizeof tmp);
        if (n < 0) return false;
        return tx_raw(s, c, tmp, (size_t)n);
    }
    uint8_t tmp[16 + 1400];
    if (len > sizeof tmp - 16) return false;
    size_t n = frame_write_plain(type, body, len, tmp, sizeof tmp);
    if (!n) return false;
    return tx_raw(s, c, tmp, n);
}

/* control message: failing to queue it means the client is hopelessly stuck -> close */
static void send_ctl(api_server_t *s, api_client_t *c, uint16_t type, const uint8_t *body, size_t len) {
    if (!tx_frame(s, c, type, body, len)) { s->stats.tx_overflow_closed++; c->closing = true; c->tx_len = 0; }
}

static void send_scanner_state(api_server_t *s, api_client_t *c) {
    api_scanner_state_resp_t r = {0, 0, 0};
    if (s->cfg.cb.scanner_get_state) s->cfg.cb.scanner_get_state(s->cfg.cb_ctx, &r);
    uint8_t b[32];
    int n = api_enc_scanner_state_resp(&r, b, sizeof b);
    if (n >= 0) send_ctl(s, c, API_BLE_SCANNER_STATE_RESPONSE, b, (size_t)n);
}

static void send_conn_free(api_server_t *s, api_client_t *c) {
    api_conn_free_resp_t r;
    memset(&r, 0, sizeof r);
    if (s->cfg.gatt) {
        unsigned lim = s->cfg.gatt->limit(s->cfg.gatt->ctx), used = 0;
        if (lim > GATT_MAX_CONN) lim = GATT_MAX_CONN;
        for (int i = 0; i < GATT_MAX_CONN; i++)
            if (s->gconn[i].owner >= 0 && used < API_CONN_ALLOC_MAX) r.allocated[used++] = s->gconn[i].addr;
        r.n_allocated = (uint8_t)used;
        r.limit = lim;
        r.free = lim > used ? lim - used : 0;
    } else if (s->cfg.cb.conn_free) s->cfg.cb.conn_free(s->cfg.cb_ctx, &r);
    uint8_t b[128];
    int n = api_enc_conn_free_resp(&r, b, sizeof b);
    if (n >= 0) send_ctl(s, c, API_BLE_CONNECTIONS_FREE_RESPONSE, b, (size_t)n);
}

void api_server_push_scanner_state(api_server_t *s) {
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++)
        if (s->clients[i].used && s->clients[i].hello && !s->clients[i].closing) { send_scanner_state(s, &s->clients[i]); tx_flush(s, &s->clients[i]); }
}
void api_server_push_conn_free(api_server_t *s) {
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++)
        if (s->clients[i].used && s->clients[i].sub_conn_free && !s->clients[i].closing) { send_conn_free(s, &s->clients[i]); tx_flush(s, &s->clients[i]); }
}

int api_server_push_raw_adverts(api_server_t *s, const bf_adv_t *adv, unsigned n) {
    int served = 0;
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) {
        api_client_t *c = &s->clients[i];
        if (!c->used || !c->sub_raw || c->closing) continue;
        unsigned off = 0;
        while (off < n) {
            unsigned cnt = n - off > API_RAW_ADV_MAX ? API_RAW_ADV_MAX : n - off;
            uint8_t b[1400];
            int len = -1;
            for (; cnt; cnt = cnt > 1 ? cnt - 1 : 0) { /* shrink until the body fits one data frame */
                api_raw_advs_resp_t r;
                r.count = (uint8_t)cnt;
                for (unsigned k = 0; k < cnt; k++) {
                    const bf_adv_t *a = &adv[off + k];
                    r.adv[k].address = a->addr;
                    r.adv[k].rssi = a->rssi;
                    r.adv[k].address_type = a->addr_type;
                    r.adv[k].data_len = a->len > API_RAW_ADV_DATA_MAX ? API_RAW_ADV_DATA_MAX : a->len;
                    memcpy(r.adv[k].data, a->data, r.adv[k].data_len);
                }
                len = api_enc_raw_advs_resp(&r, b, sizeof b);
                if (len >= 0 && len <= NOISE_MAX_BODY) break;
            }
            if (!cnt) { cnt = 1; len = -1; } /* cannot happen with 62-byte adverts; skip one */
            if (len >= 0 && tx_frame(s, c, API_BLE_RAW_ADVERTISEMENTS_RESPONSE, b, (size_t)len)) {
                s->stats.adv_batches_sent++; s->stats.advs_sent += cnt; served++;
            } else {
                s->stats.adv_batches_dropped++; s->stats.advs_dropped += cnt;
            }
            off += cnt;
        }
        tx_flush(s, c);
    }
    return served;
}


/* ---- GATT plumbing: per-address ownership, dispatch to the backend, completion events -> owner client ---- */
static api_gconn_t *gfind(api_server_t *s, uint64_t addr) {
    for (int i = 0; i < GATT_MAX_CONN; i++) if (s->gconn[i].owner >= 0 && s->gconn[i].addr == addr) return &s->gconn[i];
    return NULL;
}
static api_gconn_t *galloc(api_server_t *s) {
    unsigned lim = s->cfg.gatt->limit(s->cfg.gatt->ctx), used = 0;
    api_gconn_t *f = NULL;
    for (int i = 0; i < GATT_MAX_CONN; i++) { if (s->gconn[i].owner >= 0) used++; else if (!f) f = &s->gconn[i]; }
    return used < lim ? f : NULL;
}
/* queue one control frame to client idx and flush (events arrive outside the socket handlers) */
static void gsend(api_server_t *s, int idx, uint16_t type, const uint8_t *b, size_t n) {
    if (idx < 0) return;
    api_client_t *c = &s->clients[idx];
    if (!c->used || c->closing) return;
    send_ctl(s, c, type, b, n);
    tx_flush(s, c);
}
static void g_conn_resp(api_server_t *s, int idx, uint64_t addr, bool connected, uint16_t mtu, int err) {
    api_ble_device_conn_resp_t r = {addr, connected, mtu, err};
    uint8_t b[48];
    int n = api_enc_ble_device_conn_resp(&r, b, sizeof b);
    if (n >= 0) gsend(s, idx, API_BLE_DEVICE_CONNECTION_RESPONSE, b, (size_t)n);
}
static void g_error(api_server_t *s, int idx, uint64_t addr, uint32_t handle, int err) {
    api_ble_gatt_error_t r = {addr, handle, err};
    uint8_t b[48];
    int n = api_enc_ble_gatt_error(&r, b, sizeof b);
    if (n >= 0) gsend(s, idx, API_BLE_GATT_ERROR_RESPONSE, b, (size_t)n);
}
static void g_handle_msg(api_server_t *s, int idx, uint16_t type, uint64_t addr, uint32_t handle) {
    api_ble_handle_msg_t r = {addr, handle};
    uint8_t b[48];
    int n = api_enc_ble_handle_msg(&r, b, sizeof b);
    if (n >= 0) gsend(s, idx, type, b, (size_t)n);
}
static void g_status(api_server_t *s, int idx, uint16_t type, uint64_t addr, bool ok, int err) {
    api_ble_status_resp_t r = {addr, ok, err};
    uint8_t b[48];
    int n = api_enc_ble_status_resp(&r, b, sizeof b);
    if (n >= 0) gsend(s, idx, type, b, (size_t)n);
}
static void g_data_msg(api_server_t *s, int idx, uint16_t type, uint64_t addr, uint32_t handle, const uint8_t *d, size_t len) {
    api_ble_data_msg_t r;
    if (len > API_GATT_DATA_MAX) len = API_GATT_DATA_MAX;
    r.address = addr; r.handle = handle; r.data_len = (uint16_t)len;
    memcpy(r.data, d, len);
    uint8_t b[API_GATT_DATA_MAX + 40];
    int n = api_enc_ble_data_msg(&r, b, sizeof b);
    if (n >= 0) gsend(s, idx, type, b, (size_t)n);
}

/* events (backend -> server) */
#define EV_S(ctx) ((api_server_t *)(ctx))
static void ev_connected(void *ctx, uint64_t addr, int status, uint16_t mtu) {
    api_server_t *s = EV_S(ctx);
    api_gconn_t *g = gfind(s, addr);
    if (!g || g->connected) return;
    int o = g->owner;
    if (status == 0) { g->connected = true; g->mtu = mtu; g_conn_resp(s, o, addr, true, mtu, 0); }
    else { g->owner = -1; g_conn_resp(s, o, addr, false, 0, status); }
    api_server_push_conn_free(s);
}
static void ev_disconnected(void *ctx, uint64_t addr, int reason) {
    api_server_t *s = EV_S(ctx);
    api_gconn_t *g = gfind(s, addr);
    if (!g) return;
    int o = g->owner;
    g->owner = -1;
    g_conn_resp(s, o, addr, false, 0, reason);
    api_server_push_conn_free(s);
}
static int owner_of(api_server_t *s, uint64_t addr) { api_gconn_t *g = gfind(s, addr); return g ? g->owner : -1; }
static void ev_services_chunk(void *ctx, uint64_t addr, const api_gatt_service_t *svc) {
    api_server_t *s = EV_S(ctx);
    int o = owner_of(s, addr);
    uint8_t b[1100];
    size_t used = 0;
    int n = api_enc_gatt_services_fill(addr, svc, 1, b, sizeof b, &used);
    if (n >= 0 && used == 1) gsend(s, o, API_BLE_GATT_GET_SERVICES_RESPONSE, b, (size_t)n);
}
static void ev_services_done(void *ctx, uint64_t addr, int status) {
    api_server_t *s = EV_S(ctx);
    int o = owner_of(s, addr);
    if (status) { g_error(s, o, addr, 0, status); return; }
    api_ble_addr_msg_t r = {addr};
    uint8_t b[24];
    int n = api_enc_ble_addr_msg(&r, b, sizeof b);
    if (n >= 0) gsend(s, o, API_BLE_GATT_GET_SERVICES_DONE_RESPONSE, b, (size_t)n);
}
static void ev_read(void *ctx, uint64_t addr, uint16_t h, const uint8_t *d, size_t len) {
    g_data_msg(EV_S(ctx), owner_of(EV_S(ctx), addr), API_BLE_GATT_READ_RESPONSE, addr, h, d, len);
}
static void ev_write(void *ctx, uint64_t addr, uint16_t h) {
    g_handle_msg(EV_S(ctx), owner_of(EV_S(ctx), addr), API_BLE_GATT_WRITE_RESPONSE, addr, h);
}
static void ev_notify_set(void *ctx, uint64_t addr, uint16_t h) {
    g_handle_msg(EV_S(ctx), owner_of(EV_S(ctx), addr), API_BLE_GATT_NOTIFY_RESPONSE, addr, h);
}
static void ev_notify_data(void *ctx, uint64_t addr, uint16_t h, const uint8_t *d, size_t len) {
    g_data_msg(EV_S(ctx), owner_of(EV_S(ctx), addr), API_BLE_GATT_NOTIFY_DATA_RESPONSE, addr, h, d, len);
}
static void ev_error(void *ctx, uint64_t addr, uint16_t h, int err) {
    g_error(EV_S(ctx), owner_of(EV_S(ctx), addr), addr, h, err);
}
/* pair needs a link (owner); unpair/clear-cache may run unconnected -> misc_client */
static int misc_target(api_server_t *s, uint64_t addr) {
    int o = owner_of(s, addr);
    return o >= 0 ? o : s->misc_client;
}
static void ev_pairing(void *ctx, uint64_t addr, bool ok, int err) {
    g_status(EV_S(ctx), owner_of(EV_S(ctx), addr), API_BLE_DEVICE_PAIRING_RESPONSE, addr, ok, err);
}
static void ev_unpairing(void *ctx, uint64_t addr, bool ok, int err) {
    g_status(EV_S(ctx), misc_target(EV_S(ctx), addr), API_BLE_DEVICE_UNPAIRING_RESPONSE, addr, ok, err);
}
static void ev_clear_cache(void *ctx, uint64_t addr, bool ok, int err) {
    g_status(EV_S(ctx), misc_target(EV_S(ctx), addr), API_BLE_DEVICE_CLEAR_CACHE_RESPONSE, addr, ok, err);
}

static void gatt_attach(api_server_t *s) {
    if (!s->cfg.gatt) return;
    gatt_events_t e = {s, ev_connected, ev_disconnected, ev_services_chunk, ev_services_done, ev_read, ev_write,
                       ev_notify_set, ev_notify_data, ev_error, ev_pairing, ev_unpairing, ev_clear_cache};
    s->gev = e;
    s->cfg.gatt->set_events(s->cfg.gatt->ctx, &s->gev);
}

/* a client went away: drop all its links */
static void gatt_release_client(api_server_t *s, int idx) {
    if (!s->cfg.gatt) return;
    bool changed = false;
    for (int i = 0; i < GATT_MAX_CONN; i++) {
        if (s->gconn[i].owner != idx) continue;
        s->cfg.gatt->disconnect(s->cfg.gatt->ctx, s->gconn[i].addr);
        s->gconn[i].owner = -1;
        changed = true;
    }
    if (s->misc_client == idx) s->misc_client = -1;
    if (changed) api_server_push_conn_free(s);
}

/* returns true if the frame was a BLE device/GATT request */
static bool gatt_frame(api_server_t *s, api_client_t *c, const frame_t *f) {
    int me = (int)(c - s->clients);
    const gatt_backend_t *be = s->cfg.gatt;
    void *bc = be ? be->ctx : NULL;
    uint64_t addr = 0;
    uint32_t handle = 0;
    switch (f->type) {
    case API_BLE_DEVICE_REQUEST: {
        api_ble_device_req_t r;
        memset(&r, 0, sizeof r);
        if (!api_dec_ble_device_req(&r, f->body, f->len)) return true;
        addr = r.address;
        api_gconn_t *g = be ? gfind(s, addr) : NULL;
        switch (r.request_type) {
        case API_BLE_DEV_CONNECT: case API_BLE_DEV_CONNECT_V3_WITH_CACHE: case API_BLE_DEV_CONNECT_V3_WITHOUT_CACHE:
            if (!be) { g_conn_resp(s, me, addr, false, 0, GATT_ERR_FAIL); return true; }
            if (g) { /* already known: owner gets its state again, anybody else is told busy */
                if (g->owner == me && g->connected) g_conn_resp(s, me, addr, true, g->mtu, 0);
                else if (g->owner != me) g_conn_resp(s, me, addr, false, 0, GATT_ERR_BUSY);
                return true;
            }
            g = galloc(s);
            if (!g) { g_conn_resp(s, me, addr, false, 0, GATT_ERR_BUSY); return true; }
            g->addr = addr; g->owner = (int8_t)me; g->connected = false; g->mtu = 23;
            if (be->connect(bc, addr, (uint8_t)(r.has_address_type ? r.address_type : 0), r.request_type != API_BLE_DEV_CONNECT_V3_WITHOUT_CACHE)) {
                g->owner = -1;
                g_conn_resp(s, me, addr, false, 0, GATT_ERR_FAIL);
                return true;
            }
            api_server_push_conn_free(s);
            break;
        case API_BLE_DEV_DISCONNECT:
            if (g && g->owner == me) {
                be->disconnect(bc, addr);
                g->owner = -1;
                g_conn_resp(s, me, addr, false, 0, 0);
                api_server_push_conn_free(s);
            } else if (!g) g_conn_resp(s, me, addr, false, 0, 0);
            break;
        case API_BLE_DEV_PAIR:
            if (!g || g->owner != me || !g->connected || !be->pair) { g_status(s, me, API_BLE_DEVICE_PAIRING_RESPONSE, addr, false, GATT_ERR_NOT_CONNECTED); break; }
            if (be->pair(bc, addr)) g_status(s, me, API_BLE_DEVICE_PAIRING_RESPONSE, addr, false, GATT_ERR_FAIL);
            break;
        case API_BLE_DEV_UNPAIR:
            if (!be || (g && g->owner != me)) { g_status(s, me, API_BLE_DEVICE_UNPAIRING_RESPONSE, addr, false, GATT_ERR_NOT_CONNECTED); break; }
            s->misc_client = (int8_t)me;
            if (be->unpair(bc, addr)) g_status(s, me, API_BLE_DEVICE_UNPAIRING_RESPONSE, addr, false, GATT_ERR_FAIL);
            break;
        case API_BLE_DEV_CLEAR_CACHE:
            if (!be || (g && g->owner != me)) { g_status(s, me, API_BLE_DEVICE_CLEAR_CACHE_RESPONSE, addr, false, GATT_ERR_NOT_CONNECTED); break; }
            s->misc_client = (int8_t)me;
            if (be->clear_cache(bc, addr)) g_status(s, me, API_BLE_DEVICE_CLEAR_CACHE_RESPONSE, addr, false, GATT_ERR_FAIL);
            break;
        default: break;
        }
        return true;
    }
    case API_BLE_GATT_GET_SERVICES_REQUEST: {
        api_ble_addr_msg_t r = {0};
        if (!api_dec_ble_addr_msg(&r, f->body, f->len)) return true;
        addr = r.address;
        break;
    }
    case API_BLE_GATT_READ_REQUEST: case API_BLE_GATT_READ_DESCRIPTOR_REQUEST: {
        api_ble_handle_msg_t r = {0};
        if (!api_dec_ble_handle_msg(&r, f->body, f->len)) return true;
        addr = r.address; handle = r.handle;
        break;
    }
    case API_BLE_GATT_WRITE_REQUEST: case API_BLE_GATT_WRITE_DESCRIPTOR_REQUEST: {
        static api_ble_write_req_t w; /* big; single-threaded server */
        memset(&w, 0, sizeof w);
        bool ok = f->type == API_BLE_GATT_WRITE_REQUEST ? api_dec_ble_write_req(&w, f->body, f->len) : false;
        if (f->type == API_BLE_GATT_WRITE_DESCRIPTOR_REQUEST) {
            api_ble_data_msg_t d;
            memset(&d, 0, sizeof d);
            ok = api_dec_ble_data_msg(&d, f->body, f->len);
            w.address = d.address; w.handle = d.handle; w.response = true; w.data_len = d.data_len;
            memcpy(w.data, d.data, d.data_len);
        }
        if (!ok) return true;
        addr = w.address; handle = w.handle;
        api_gconn_t *g = be ? gfind(s, addr) : NULL;
        if (!g || g->owner != me || !g->connected) { g_error(s, me, addr, handle, GATT_ERR_NOT_CONNECTED); return true; }
        if (be->write(bc, addr, (uint16_t)handle, w.data, w.data_len, w.response, f->type == API_BLE_GATT_WRITE_DESCRIPTOR_REQUEST))
            g_error(s, me, addr, handle, GATT_ERR_FAIL);
        return true;
    }
    case API_BLE_GATT_NOTIFY_REQUEST: {
        api_ble_notify_req_t r = {0};
        if (!api_dec_ble_notify_req(&r, f->body, f->len)) return true;
        addr = r.address; handle = r.handle;
        api_gconn_t *g = be ? gfind(s, addr) : NULL;
        if (!g || g->owner != me || !g->connected) { g_error(s, me, addr, handle, GATT_ERR_NOT_CONNECTED); return true; }
        if (be->notify(bc, addr, (uint16_t)handle, r.enable)) g_error(s, me, addr, handle, GATT_ERR_FAIL);
        return true;
    }
    default: return false;
    }
    /* get services / read / read descriptor */
    api_gconn_t *g = be ? gfind(s, addr) : NULL;
    if (!g || g->owner != me || !g->connected) { g_error(s, me, addr, handle, GATT_ERR_NOT_CONNECTED); return true; }
    int rc;
    if (f->type == API_BLE_GATT_GET_SERVICES_REQUEST) rc = be->get_services(bc, addr);
    else rc = be->read(bc, addr, (uint16_t)handle, f->type == API_BLE_GATT_READ_DESCRIPTOR_REQUEST);
    if (rc) g_error(s, me, addr, handle, GATT_ERR_FAIL);
    return true;
}

/* ---- message handling ---- */
static void on_frame(api_server_t *s, api_client_t *c, const frame_t *f) {
    s->stats.rx_frames++;
    uint8_t b[512];
    int n;
    switch (f->type) {
    case API_HELLO_REQUEST: {
        api_hello_req_t rq;
        api_dec_hello_req(&rq, f->body, f->len);
        api_hello_resp_t r;
        memset(&r, 0, sizeof r);
        r.api_version_major = 1; r.api_version_minor = 10;
        cstr(r.server_info, sizeof r.server_info, s->cfg.server_info ? s->cfg.server_info : "xzg ble proxy");
        cstr(r.name, sizeof r.name, s->cfg.name);
        n = api_enc_hello_resp(&r, b, sizeof b);
        if (n >= 0) send_ctl(s, c, API_HELLO_RESPONSE, b, (size_t)n);
        c->hello = true;
        break;
    }
    case API_CONNECT_REQUEST: {
        api_connect_resp_t r = {false};
        n = api_enc_connect_resp(&r, b, sizeof b);
        if (n >= 0) send_ctl(s, c, API_CONNECT_RESPONSE, b, (size_t)n);
        break;
    }
    case API_DISCONNECT_REQUEST:
        send_ctl(s, c, API_DISCONNECT_RESPONSE, NULL, 0);
        c->closing = true;
        break;
    case API_PING_REQUEST: send_ctl(s, c, API_PING_RESPONSE, NULL, 0); break;
    case API_DEVICE_INFO_REQUEST: {
        api_device_info_resp_t r;
        memset(&r, 0, sizeof r);
        cstr(r.name, sizeof r.name, s->cfg.name);
        cstr(r.mac_address, sizeof r.mac_address, s->cfg.mac_address);
        cstr(r.esphome_version, sizeof r.esphome_version, s->cfg.esphome_version ? s->cfg.esphome_version : "2025.1.0");
        cstr(r.model, sizeof r.model, s->cfg.model);
        cstr(r.manufacturer, sizeof r.manufacturer, s->cfg.manufacturer);
        r.bluetooth_proxy_feature_flags = s->cfg.bluetooth_proxy_feature_flags;
        cstr(r.bluetooth_mac_address, sizeof r.bluetooth_mac_address, s->cfg.bluetooth_mac_address);
        n = api_enc_device_info_resp(&r, b, sizeof b);
        if (n >= 0) send_ctl(s, c, API_DEVICE_INFO_RESPONSE, b, (size_t)n);
        break;
    }
    case API_LIST_ENTITIES_REQUEST:
        if (s->cfg.cb.get_entity) {
            uint16_t id;
            for (size_t i = 0; i < 64; i++) {
                n = s->cfg.cb.get_entity(s->cfg.cb_ctx, i, b, sizeof b, &id);
                if (n < 0) break;
                send_ctl(s, c, id, b, (size_t)n);
            }
        }
        send_ctl(s, c, API_LIST_ENTITIES_DONE, NULL, 0);
        break;
    case API_SUBSCRIBE_STATES_REQUEST:
        c->sub_states = true;
        if (s->cfg.cb.get_state) {
            uint16_t id;
            for (size_t i = 0; i < 64; i++) {
                n = s->cfg.cb.get_state(s->cfg.cb_ctx, i, b, sizeof b, &id);
                if (n < 0) break;
                send_ctl(s, c, id, b, (size_t)n);
            }
        }
        break;
    case API_SUBSCRIBE_LOGS_REQUEST:
    case API_SUBSCRIBE_HA_STATES_REQUEST:
        break; /* accepted, nothing to send */
    case API_GET_TIME_REQUEST: {
        api_get_time_resp_t r;
        memset(&r, 0, sizeof r);
        r.epoch_seconds = (uint32_t)time(NULL);
        n = api_enc_get_time_resp(&r, b, sizeof b);
        if (n >= 0) send_ctl(s, c, API_GET_TIME_RESPONSE, b, (size_t)n);
        break;
    }
    case API_SUBSCRIBE_BLE_ADVERTISEMENTS_REQUEST: {
        api_sub_adv_req_t r = {0};
        api_dec_sub_adv_req(&r, f->body, f->len);
        bool was = c->sub_raw;
        c->sub_adv = true;
        c->sub_raw = (r.flags & 1u) != 0; /* bit0 = raw */
        send_scanner_state(s, c);
        if (was != c->sub_raw && s->cfg.cb.adv_subscribers_changed)
            s->cfg.cb.adv_subscribers_changed(s->cfg.cb_ctx, api_server_adv_subscribers(s));
        break;
    }
    case API_SUBSCRIBE_BLE_CONNECTIONS_FREE_REQUEST:
        c->sub_conn_free = true;
        send_conn_free(s, c);
        send_scanner_state(s, c);
        break;
    case API_BLE_SCANNER_SET_MODE_REQUEST: {
        api_scanner_set_mode_req_t r = {0};
        if (api_dec_scanner_set_mode_req(&r, f->body, f->len) && s->cfg.cb.scanner_set_mode)
            s->cfg.cb.scanner_set_mode(s->cfg.cb_ctx, r.mode);
        api_server_push_scanner_state(s);
        break;
    }
    default:
        if (s->cfg.cb.unhandled_msg && s->cfg.cb.unhandled_msg(s->cfg.cb_ctx, f->type, f->body, f->len)) break;
        if (!gatt_frame(s, c, f)) s->stats.unknown_msgs++;
        break;
    }
}

static void fail_noise(api_server_t *s, api_client_t *c, const char *txt) {
    uint8_t f[3 + 1 + 40];
    size_t tl = strnlen(txt, 40);
    f[0] = 1; f[1] = 0; f[2] = (uint8_t)(1 + tl); f[3] = 1;
    memcpy(f + 4, txt, tl);
    tx_raw(s, c, f, 4 + tl);
    s->stats.proto_errors++;
    c->closing = true; /* keep tx so the error frame is flushed */
}

static void noise_frame(api_server_t *s, api_client_t *c, const uint8_t *pl, size_t len) {
    if (c->ns == 1) {
        uint8_t out[3 + 1 + 64 + 24];
        int n = noise_server_hello(&c->noise, s->cfg.name ? s->cfg.name : "", s->cfg.mac_address ? s->cfg.mac_address : "", out, sizeof out);
        if (n < 0 || !tx_raw(s, c, out, (size_t)n)) { c->closing = true; c->tx_len = 0; return; }
        c->ns = 2;
    } else if (c->ns == 2) {
        uint8_t out[3 + 1 + 48 + 40];
        int err = 0;
        int n = noise_handshake(&c->noise, pl, len, out, sizeof out, &err);
        if (n < 0) { c->closing = true; c->tx_len = 0; return; }
        tx_raw(s, c, out, (size_t)n);
        if (err) { s->stats.proto_errors++; logf_(s, "api: noise handshake failed (%d)", err, 0); c->closing = true; return; }
        c->ns = 3;
    } else {
        uint16_t type;
        size_t bl;
        int rc = noise_decrypt_frame(&c->noise, pl, len, &type, c->rx_buf, sizeof c->rx_buf, &bl);
        if (rc) { s->stats.proto_errors++; c->closing = true; c->tx_len = 0; return; }
        frame_t f = {type, c->rx_buf, bl};
        on_frame(s, c, &f);
    }
}

static void noise_feed(api_server_t *s, api_client_t *c, const uint8_t *p, size_t len) {
    size_t off = 0;
    while (off < len && !c->closing) {
        if (c->ns == 0) {
            if (p[off] != 1) { fail_noise(s, c, "Bad indicator byte"); return; } /* plaintext client */
            c->ns = 1;
        }
        size_t want = c->nhave < 3 ? 3 - c->nhave : 3 + (((size_t)c->nbuf[1] << 8) | c->nbuf[2]) - c->nhave;
        size_t take = len - off < want ? len - off : want;
        memcpy(c->nbuf + c->nhave, p + off, take);
        c->nhave += (uint16_t)take; off += take;
        if (c->nhave == 3) {
            size_t pl = ((size_t)c->nbuf[1] << 8) | c->nbuf[2];
            if (c->nbuf[0] != 1 || 3 + pl > sizeof c->nbuf) { fail_noise(s, c, "Bad packet"); return; }
        }
        if (c->nhave >= 3 && c->nhave == 3 + (((size_t)c->nbuf[1] << 8) | c->nbuf[2])) {
            size_t pl = c->nhave - 3;
            c->nhave = 0;
            noise_frame(s, c, c->nbuf + 3, pl);
        }
    }
}

static void client_read(api_server_t *s, api_client_t *c) {
    uint8_t buf[512];
    for (int iter = 0; iter < 8 && !c->closing; iter++) {
        ssize_t r = recv(c->fd, buf, sizeof buf, 0);
        if (r == 0) { c->closing = true; c->tx_len = 0; return; }
        if (r < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            if (errno == EINTR) continue;
            c->closing = true; c->tx_len = 0; return;
        }
        c->last_rx_ms = now(s);
        if (s->cfg.noise_psk) { noise_feed(s, c, buf, (size_t)r); continue; }
        size_t off = 0;
        while (off < (size_t)r && !c->closing) {
            int used = frame_rx_feed(&c->rx, buf + off, (size_t)r - off);
            if (used < 0) { s->stats.proto_errors++; c->closing = true; c->tx_len = 0; return; }
            off += (size_t)used;
            frame_t f;
            if (frame_rx_get(&c->rx, &f)) { on_frame(s, c, &f); frame_rx_next(&c->rx); }
            else if (used == 0) break;
        }
    }
}

extern bool access_fd_allowed(int fd, unsigned svc) __attribute__((weak));

static void accept_all(api_server_t *s) {
    for (;;) {
        int fd = accept(s->listen_fd, NULL, NULL);
        if (fd < 0) return;
        if (access_fd_allowed && !access_fd_allowed(fd, 8u)) { close(fd); continue; } /* firmware IP filter (weak hook) */
        api_client_t *c = NULL;
        unsigned used = 0;
        for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) {
            if (s->clients[i].used) used++;
            else if (!c) c = &s->clients[i];
        }
        if (!c || used >= s->cfg.max_clients) { close(fd); s->stats.rejected++; continue; }
        set_nb(fd);
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        memset(c, 0, sizeof *c);
        c->fd = fd;
        c->used = true;
        c->last_rx_ms = c->start_ms = now(s);
        if (s->cfg.noise_psk) noise_init(&c->noise, s->cfg.noise_crypto, s->cfg.noise_psk);
        frame_rx_init(&c->rx, c->rx_buf, sizeof c->rx_buf, sizeof c->rx_buf);
        s->stats.accepted++;
        logf_(s, "api: client connected (%d active)", (int)used + 1, 0);
    }
}

int api_server_poll(api_server_t *s, int timeout_ms) {
    struct pollfd p[API_SERVER_MAX_CLIENTS + 1];
    int idx[API_SERVER_MAX_CLIENTS + 1];
    int np = 0;
    p[np].fd = s->listen_fd; p[np].events = POLLIN; idx[np] = -1; np++;
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) {
        api_client_t *c = &s->clients[i];
        if (!c->used) continue;
        p[np].fd = c->fd;
        p[np].events = (c->closing ? 0 : POLLIN) | (c->tx_len ? POLLOUT : 0);
        idx[np] = i; np++;
    }
    int r = poll(p, (nfds_t)np, timeout_ms);
    if (r > 0) {
        for (int k = 0; k < np; k++) {
            if (!p[k].revents) continue;
            if (idx[k] < 0) { accept_all(s); continue; }
            api_client_t *c = &s->clients[idx[k]];
            if (p[k].revents & (POLLERR | POLLNVAL)) { c->closing = true; c->tx_len = 0; continue; }
            if (p[k].revents & (POLLIN | POLLHUP)) client_read(s, c);
            if (c->tx_len && !(c->closing && !c->tx_len)) tx_flush(s, c);
        }
    }
    uint32_t t = now(s);
    if (s->cfg.gatt && s->cfg.gatt->poll) s->cfg.gatt->poll(s->cfg.gatt->ctx, t);
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) {
        api_client_t *c = &s->clients[i];
        if (!c->used) continue;
        if (!c->closing && (uint32_t)(t - c->last_rx_ms) > s->cfg.client_timeout_ms) {
            s->stats.timeouts++; logf_(s, "api: client timeout", 0, 0); c->closing = true;
        }
        if (!c->closing && s->cfg.noise_psk && c->ns != 3 && (uint32_t)(t - c->start_ms) > API_SERVER_HS_TIMEOUT_MS) {
            s->stats.timeouts++; logf_(s, "api: noise handshake timeout", 0, 0); c->closing = true; c->tx_len = 0;
        }
        if (c->closing) { tx_flush(s, c); if (!c->tx_len || (uint32_t)(t - c->last_rx_ms) > s->cfg.client_timeout_ms + 5000) client_close(s, c); }
    }
    return (int)api_server_client_count(s);
}

int api_server_push_state(api_server_t *s, uint16_t type, const uint8_t *body, size_t len) {
    int n = 0;
    for (int i = 0; i < API_SERVER_MAX_CLIENTS; i++) {
        api_client_t *c = &s->clients[i];
        if (c->used && !c->closing && c->sub_states && tx_frame(s, c, type, body, len)) n++;
    }
    return n;
}
