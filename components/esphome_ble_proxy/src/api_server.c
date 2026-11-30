/* ESPHome native API server (plaintext or Noise). See api_server.h. */
#include "api_server.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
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
    if (s->cfg.cb.conn_free) s->cfg.cb.conn_free(s->cfg.cb_ctx, &r);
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
        s->stats.unknown_msgs++;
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

static void accept_all(api_server_t *s) {
    for (;;) {
        int fd = accept(s->listen_fd, NULL, NULL);
        if (fd < 0) return;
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
