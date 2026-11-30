/* NimBLE GATT-client backend (central role) for the ESPHome BLE proxy API server.
 * Threading: vtable calls come from the API thread; they only validate and post a command to the NimBLE host
 * eventq. ALL link state is owned by the host task. Results go back through a small spinlock-protected event
 * queue that poll() (API thread) drains, so the gatt_events_t contract (asynchronous, API thread) holds. */
#include "gatt_nimble.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "nimble/nimble_port.h"
#include "host/ble_hs.h"
#include "host/ble_gatt.h"
#include "esphome_ble_proxy.h"

static const char *TAG = "gatt_nimble";

#define HEAP_MIN_FREE 20480
#define HEAP_MIN_BLOCK 8192
#define SVC_ALLOC_MIN 16384
#define CONNECT_TIMEOUT_MS 10000
#define OPQ_N 6
#define MAX_SVCS 32
#define OUTQ_N 32

enum { OP_READ, OP_WRITE, OP_NOTIFY, OP_SERVICES };
typedef struct { uint8_t kind; bool desc, resp, enable; uint16_t handle, len; uint8_t *data; } op_t;

typedef struct { uint16_t start, end; api_uuid_t uuid; } svc_rec_t;

typedef struct {
    bool pairing, used, reported, local_disc, connecting, mtu_pending;
    uint8_t retried;
    uint64_t addr;
    uint8_t addr_type;
    uint16_t conn;             /* BLE_HS_CONN_HANDLE_NONE until connected */
    uint16_t mtu;
    op_t q[OPQ_N]; uint8_t qh, qn;
    bool busy;                 /* an op is in flight */
    /* in-flight op scratch */
    uint8_t *rbuf; uint16_t rlen;
    uint8_t nstep; uint8_t nprops; uint16_t ncccd;
    /* discovery */
    svc_rec_t *svcs; uint8_t nsvc, isvc;
    api_gatt_service_t *cur; uint8_t ichr; uint16_t cdef[API_GATT_CHARS_MAX];
} link_t;

typedef struct { uint8_t kind; uint64_t addr; uint16_t handle; int v; uint16_t mtu; uint16_t len; uint8_t *data; } oev_t;
enum { E_CONN, E_DISC, E_SVC, E_SVC_DONE, E_READ, E_WRITE, E_NSET, E_NDATA, E_ERR, E_PAIR, E_UNPAIR, E_CLEAR };

static gatt_events_t s_ev;
static link_t s_l[GATT_MAX_CONN];
static unsigned s_limit = 2;
static volatile unsigned s_used;
static unsigned s_connecting;
static oev_t s_out[OUTQ_N]; static uint8_t s_oh, s_on;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_own_type;

/* ------------------------------------------------------------------ helpers */
static int map_err(int rc)
{
    if (rc == 0) return 0;
    if (rc >= 0x100 && rc < 0x200) return rc - 0x100;   /* ATT error code */
    if (rc >= 0x200 && rc < 0x300) return rc - 0x200;   /* HCI error code */
    if (rc == BLE_HS_EBUSY) return GATT_ERR_BUSY;
    return GATT_ERR_FAIL;
}
static void mac_to(uint64_t m, uint8_t *v) { for (int i = 0; i < 6; i++) { v[i] = (uint8_t)m; m >>= 8; } }
static void uuid_conv(api_uuid_t *o, const ble_uuid_any_t *u)
{
    char s[BLE_UUID_STR_LEN];
    if (u->u.type == BLE_UUID_TYPE_16) snprintf(s, sizeof s, "%04x", (unsigned)u->u16.value);
    else if (u->u.type == BLE_UUID_TYPE_32) snprintf(s, sizeof s, "%08x", (unsigned)u->u32.value);
    else ble_uuid_to_str(&u->u, s);
    memset(o, 0, sizeof *o);
    api_uuid_from_str(o, s);
}

static void oput(uint8_t kind, uint64_t addr, uint16_t handle, int v, uint16_t mtu, const uint8_t *data, size_t len)
{
    uint8_t *cp = NULL;
    if (data && len) { cp = malloc(len); if (!cp) { ESP_LOGW(TAG, "oom event %u", kind); return; } memcpy(cp, data, len); }
    oev_t e = { kind, addr, handle, v, mtu, (uint16_t)len, cp };
    if (kind == E_SVC) { e.data = (uint8_t *)data; e.len = 0; }   /* ownership of the service struct is passed */
    portENTER_CRITICAL(&s_mux);
    bool ok = s_on < OUTQ_N;
    if (ok) { s_out[(s_oh + s_on) % OUTQ_N] = e; s_on++; }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) { ESP_LOGW(TAG, "out queue full, event %u dropped", kind); free(e.data); }
}
static void oput_svc(uint64_t addr, api_gatt_service_t *svc) { oput(E_SVC, addr, 0, 0, 0, (const uint8_t *)svc, 0); }

static link_t *lfind(uint64_t a) { for (int i = 0; i < GATT_MAX_CONN; i++) if (s_l[i].used && s_l[i].addr == a) return &s_l[i]; return NULL; }
static link_t *lconn(uint16_t ch) { for (int i = 0; i < GATT_MAX_CONN; i++) if (s_l[i].used && s_l[i].conn == ch && ch != BLE_HS_CONN_HANDLE_NONE) return &s_l[i]; return NULL; }

static void op_free(op_t *o) { free(o->data); o->data = NULL; }
static void lfree(link_t *l)
{
    for (int i = 0; i < OPQ_N; i++) op_free(&l->q[i]);
    free(l->rbuf); free(l->svcs); free(l->cur);
    if (l->connecting && s_connecting) s_connecting--;
    memset(l, 0, sizeof *l);
    l->conn = BLE_HS_CONN_HANDLE_NONE;
    unsigned n = 0; for (int i = 0; i < GATT_MAX_CONN; i++) if (s_l[i].used) n++;
    s_used = n;
}
static void connecting_done(link_t *l)
{
    if (l->connecting) { l->connecting = false; if (s_connecting) s_connecting--; }
    if (!s_connecting) esphome_ble_scan_resume();
}

static void next_op(link_t *l);
static void op_done(link_t *l)
{
    if (l->qn) { op_free(&l->q[l->qh]); l->qh = (l->qh + 1) % OPQ_N; l->qn--; }
    l->busy = false; free(l->rbuf); l->rbuf = NULL; l->rlen = 0; l->nstep = 0;
    next_op(l);
}
static void op_fail(link_t *l, uint16_t handle, int rc)
{
    ESP_LOGW(TAG, "op fail h=%u rc=%d step=%u kind=%u", handle, rc, l->nstep, l->qn ? l->q[l->qh].kind : 99);
    oput(E_ERR, l->addr, handle, map_err(rc), 0, NULL, 0);
    op_done(l);
}

/* ------------------------------------------------------------------ discovery */
static void disc_next_service(link_t *l);
static void disc_finish(link_t *l, int rc)
{
    free(l->svcs); l->svcs = NULL; free(l->cur); l->cur = NULL;
    if (rc == 0) { oput(E_SVC_DONE, l->addr, 0, 0, 0, NULL, 0); op_done(l); }
    else op_fail(l, 0, rc);
}
static void disc_next_desc(link_t *l);
static int dsc_cb(uint16_t ch, const struct ble_gatt_error *er, uint16_t chr_val, const struct ble_gatt_dsc *d, void *arg)
{
    link_t *l = lconn(ch); (void)chr_val; (void)arg;
    if (!l || !l->cur) return 0;
    if (er->status == 0) {
        api_gatt_char_t *c = &l->cur->chars[l->ichr];
        if (c->n_descs < API_GATT_DESCS_MAX) {
            api_gatt_desc_t *dd = &c->descs[c->n_descs++];
            uuid_conv(&dd->uuid, &d->uuid); dd->handle = d->handle;
        }
        return 0;
    }
    if (er->status == BLE_HS_EDONE) { l->ichr++; disc_next_desc(l); return 0; }
    disc_finish(l, er->status);
    return 0;
}
static void disc_next_desc(link_t *l)
{
    api_gatt_service_t *s = l->cur;
    while (l->ichr < s->n_chars) {
        uint16_t start = (uint16_t)s->chars[l->ichr].handle;   /* NimBLE sends start+1: pass the value handle */
        uint16_t end = (l->ichr + 1 < s->n_chars) ? (uint16_t)(l->cdef[l->ichr + 1] - 1) : l->svcs[l->isvc].end;
        if (start >= end) { l->ichr++; continue; }
        int rc = ble_gattc_disc_all_dscs(l->conn, start, end, dsc_cb, NULL);
        if (rc) disc_finish(l, rc);
        return;
    }
    oput_svc(l->addr, s);   /* ownership moves to the event queue */
    l->cur = NULL;
    l->isvc++;
    disc_next_service(l);
}
static int chr_cb(uint16_t ch, const struct ble_gatt_error *er, const struct ble_gatt_chr *c, void *arg)
{
    link_t *l = lconn(ch); (void)arg;
    if (!l || !l->cur) return 0;
    if (er->status == 0) {
        api_gatt_service_t *s = l->cur;
        if (s->n_chars < API_GATT_CHARS_MAX) {
            api_gatt_char_t *cc = &s->chars[s->n_chars];
            uuid_conv(&cc->uuid, &c->uuid); cc->handle = c->val_handle; cc->properties = c->properties;
            l->cdef[s->n_chars] = c->def_handle;
            s->n_chars++;
        }
        return 0;
    }
    if (er->status == BLE_HS_EDONE) { l->ichr = 0; disc_next_desc(l); return 0; }
    disc_finish(l, er->status);
    return 0;
}
static void disc_next_service(link_t *l)
{
    if (l->isvc >= l->nsvc) { disc_finish(l, 0); return; }
    if (esp_get_free_heap_size() < SVC_ALLOC_MIN || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < sizeof(api_gatt_service_t) + 2048) {
        ESP_LOGW(TAG, "low heap during discovery"); disc_finish(l, BLE_HS_ENOMEM); return;
    }
    l->cur = calloc(1, sizeof(api_gatt_service_t));
    if (!l->cur) { disc_finish(l, BLE_HS_ENOMEM); return; }
    svc_rec_t *r = &l->svcs[l->isvc];
    l->cur->uuid = r->uuid; l->cur->handle = r->start;
    int rc = ble_gattc_disc_all_chrs(l->conn, r->start, r->end, chr_cb, NULL);
    if (rc) disc_finish(l, rc);
}
static int svc_cb(uint16_t ch, const struct ble_gatt_error *er, const struct ble_gatt_svc *s, void *arg)
{
    link_t *l = lconn(ch); (void)arg;
    if (!l) return 0;
    if (er->status == 0) {
        if (l->nsvc < MAX_SVCS) {
            svc_rec_t *r = &l->svcs[l->nsvc++];
            r->start = s->start_handle; r->end = s->end_handle; uuid_conv(&r->uuid, &s->uuid);
        }
        return 0;
    }
    if (er->status == BLE_HS_EDONE) { l->isvc = 0; disc_next_service(l); return 0; }
    disc_finish(l, er->status);
    return 0;
}
static void start_services(link_t *l)
{
    if (esp_get_free_heap_size() < SVC_ALLOC_MIN) { op_fail(l, 0, BLE_HS_ENOMEM); return; }
    free(l->svcs);
    l->svcs = calloc(MAX_SVCS, sizeof(svc_rec_t)); l->nsvc = 0; l->isvc = 0;
    if (!l->svcs) { op_fail(l, 0, BLE_HS_ENOMEM); return; }
    int rc = ble_gattc_disc_all_svcs(l->conn, svc_cb, NULL);
    if (rc) disc_finish(l, rc);
}

/* ------------------------------------------------------------------ read / write / notify */
static op_t *head(link_t *l) { return &l->q[l->qh]; }

static int read_cb(uint16_t ch, const struct ble_gatt_error *er, struct ble_gatt_attr *a, void *arg)
{
    link_t *l = lconn(ch); (void)arg;
    if (!l || !l->busy) return 0;
    uint16_t handle = head(l)->handle;
    if (er->status == 0 && a && a->om) {
        uint16_t n = OS_MBUF_PKTLEN(a->om);
        if (!l->rbuf) l->rbuf = malloc(API_GATT_DATA_MAX);
        if (l->rbuf && l->rlen + n <= API_GATT_DATA_MAX) { os_mbuf_copydata(a->om, 0, n, l->rbuf + l->rlen); l->rlen += n; }
        return 0;
    }
    if (er->status == BLE_HS_EDONE || er->status == 0) {
        oput(E_READ, l->addr, handle, 0, 0, l->rbuf, l->rlen);
        op_done(l);
        return 0;
    }
    op_fail(l, handle, er->status);
    return 0;
}

static int write_cb(uint16_t ch, const struct ble_gatt_error *er, struct ble_gatt_attr *a, void *arg)
{
    link_t *l = lconn(ch); (void)a; (void)arg;
    if (!l || !l->busy) return 0;
    uint16_t handle = head(l)->handle;
    if (er->status == 0) { oput(E_WRITE, l->addr, handle, 0, 0, NULL, 0); op_done(l); }
    else op_fail(l, handle, er->status);
    return 0;
}

/* notify enable: (1) discover the characteristic declaration (value handle - 1) for the properties,
 * (2) find the CCCD behind the value, (3) write it. */
static int cccd_wr_cb(uint16_t ch, const struct ble_gatt_error *er, struct ble_gatt_attr *a, void *arg)
{
    link_t *l = lconn(ch); (void)a; (void)arg;
    if (!l || !l->busy) return 0;
    uint16_t handle = head(l)->handle;
    if (er->status == 0) { oput(E_NSET, l->addr, handle, 0, 0, NULL, 0); op_done(l); }
    else op_fail(l, handle, er->status);
    return 0;
}
static void notify_write_cccd(link_t *l)
{
    op_t *o = head(l);
    uint8_t v[2] = {0, 0};
    if (o->enable) {
        if (l->nprops & 0x10) v[0] = 1; else if (l->nprops & 0x20) v[0] = 2;
        else { op_fail(l, o->handle, BLE_HS_ENOTSUP); return; }
    }
    int rc = ble_gattc_write_flat(l->conn, l->ncccd, v, 2, cccd_wr_cb, NULL);
    if (rc) op_fail(l, o->handle, rc);
}
static int ndsc_cb(uint16_t ch, const struct ble_gatt_error *er, uint16_t chr_val, const struct ble_gatt_dsc *d, void *arg)
{
    link_t *l = lconn(ch); (void)chr_val; (void)arg;
    if (!l || !l->busy || l->nstep != 2) return 0;
    if (er->status == 0) {
        if (d->uuid.u.type == BLE_UUID_TYPE_16) {
            uint16_t u = BLE_UUID16(&d->uuid.u)->value;
            if (u == 0x2902) { l->ncccd = d->handle; l->nstep = 3; notify_write_cccd(l); return 1; }
            if (u == 0x2803 || u == 0x2800) { l->nstep = 3; op_fail(l, head(l)->handle, BLE_HS_ENOENT); return 1; }
        }
        return 0;
    }
    l->nstep = 3;
    op_fail(l, head(l)->handle, er->status == BLE_HS_EDONE ? BLE_HS_ENOENT : er->status);
    return 0;
}
static int ndecl_cb(uint16_t ch, const struct ble_gatt_error *er, const struct ble_gatt_chr *c, void *arg)
{
    link_t *l = lconn(ch); (void)arg;
    if (!l || !l->busy || l->nstep != 1) return 0;
    uint16_t h = head(l)->handle;
    if (er->status == 0) { if (c && c->val_handle == h) l->nprops = c->properties; return 0; }
    if (er->status == BLE_HS_EDONE && l->nprops) {
        l->nstep = 2;
        int rc = ble_gattc_disc_all_dscs(l->conn, h, 0xFFFF, ndsc_cb, NULL);
        if (rc) { l->nstep = 3; op_fail(l, h, rc); }
        return 0;
    }
    l->nstep = 3;
    op_fail(l, h, er->status == BLE_HS_EDONE ? BLE_HS_ENOENT : er->status);
    return 0;
}

static void run_op(link_t *l)
{
    op_t *o = head(l);
    int rc = 0;
    switch (o->kind) {
    case OP_READ:
        rc = ble_gattc_read_long(l->conn, o->handle, 0, read_cb, NULL);
        if (rc) op_fail(l, o->handle, rc);
        break;
    case OP_WRITE:
        if (!o->resp) {
            rc = ble_gattc_write_no_rsp_flat(l->conn, o->handle, o->data, o->len);
            if (rc) op_fail(l, o->handle, rc); else op_done(l);
        } else if (o->len + 3u <= l->mtu) {
            rc = ble_gattc_write_flat(l->conn, o->handle, o->data, o->len, write_cb, NULL);
            if (rc) op_fail(l, o->handle, rc);
        } else {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(o->data, o->len);
            if (!om) { op_fail(l, o->handle, BLE_HS_ENOMEM); break; }
            rc = ble_gattc_write_long(l->conn, o->handle, 0, om, write_cb, NULL);
            if (rc) op_fail(l, o->handle, rc);
        }
        break;
    case OP_NOTIFY:
        if (o->handle < 2) { op_fail(l, o->handle, BLE_HS_ENOENT); break; }
        l->nstep = 1; l->nprops = 0;
        rc = ble_gattc_disc_all_chrs(l->conn, o->handle - 1, o->handle, ndecl_cb, NULL);
        if (rc) { l->nstep = 3; op_fail(l, o->handle, rc); }
        break;
    case OP_SERVICES:
        start_services(l);
        break;
    }
}
static void next_op(link_t *l)
{
    if (!l->used || l->busy || !l->qn || !l->reported) return;
    l->busy = true;
    run_op(l);
}
static void enqueue(link_t *l, const op_t *o)
{
    if (l->qn >= OPQ_N) { oput(E_ERR, l->addr, o->handle, GATT_ERR_BUSY, 0, NULL, 0); free(o->data); return; }
    l->q[(l->qh + l->qn) % OPQ_N] = *o; l->qn++;
    next_op(l);
}

/* ------------------------------------------------------------------ GAP / connect */
static int gap_cb(struct ble_gap_event *ev, void *arg);
static int do_connect(link_t *l)
{
    ble_addr_t peer = {0};
    peer.type = l->addr_type;
    mac_to(l->addr, peer.val);
    struct ble_gap_conn_params p = {0};
    p.scan_itvl = 0x60; p.scan_window = 0x30; p.itvl_min = 24; p.itvl_max = 40; p.latency = 0;
    p.supervision_timeout = 400; p.min_ce_len = 0; p.max_ce_len = 0;
    return ble_gap_connect(s_own_type, &peer, CONNECT_TIMEOUT_MS, &p, gap_cb, (void *)(intptr_t)(l - s_l));
}
static void conn_failed(link_t *l, int rc)
{
    oput(E_CONN, l->addr, 0, map_err(rc) ? map_err(rc) : GATT_ERR_FAIL, 0, NULL, 0);
    connecting_done(l);
    lfree(l);
}
static int gap_cb(struct ble_gap_event *ev, void *arg)
{
    link_t *l = &s_l[(intptr_t)arg];
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (!l->used) { if (ev->connect.status == 0) ble_gap_terminate(ev->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM); return 0; }
        if (ev->connect.status == 0) {
            l->conn = ev->connect.conn_handle; l->mtu = 23; l->mtu_pending = true;
            connecting_done(l);
            if (l->local_disc) { ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM); return 0; }
            if (ble_gattc_exchange_mtu(l->conn, NULL, NULL) != 0) {       /* continue with the default MTU */
                l->mtu_pending = false; l->reported = true; oput(E_CONN, l->addr, 0, 0, 23, NULL, 0);
            }
        } else if (l->local_disc) { connecting_done(l); lfree(l); }
        else {
            int st = ev->connect.status;
            if (!l->retried && st == BLE_HS_HCI_ERR(BLE_ERR_CONN_ESTABLISHMENT)) {   /* radio-level failure: one retry */
                l->retried = 1;
                int rc = do_connect(l);
                if (rc == 0) return 0;
                st = rc;
            }
            conn_failed(l, st);
        }
        return 0;
    case BLE_GAP_EVENT_MTU:
        if (l->used && l->mtu_pending && ev->mtu.conn_handle == l->conn) {
            l->mtu = ev->mtu.value; l->mtu_pending = false; l->reported = true;
            oput(E_CONN, l->addr, 0, 0, l->mtu, NULL, 0);
            next_op(l);
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        if (!l->used) return 0;
        if (l->reported) { if (!l->local_disc) oput(E_DISC, l->addr, 0, map_err(ev->disconnect.reason), 0, NULL, 0); }
        else if (!l->local_disc) oput(E_CONN, l->addr, 0, GATT_ERR_FAIL, 0, NULL, 0);
        connecting_done(l);
        lfree(l);
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (l->used && l->conn == ev->enc_change.conn_handle && l->pairing) {
            l->pairing = false;
            oput(E_PAIR, l->addr, 0, ev->enc_change.status ? map_err(ev->enc_change.status) : 0, 0, NULL, 0);
        }
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {     /* peer lost its bond: drop ours and retry */
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        link_t *k = lconn(ev->notify_rx.conn_handle);
        if (!k || !ev->notify_rx.om) return 0;
        uint8_t buf[API_GATT_DATA_MAX];
        uint16_t n = OS_MBUF_PKTLEN(ev->notify_rx.om);
        if (n > sizeof buf) n = sizeof buf;
        os_mbuf_copydata(ev->notify_rx.om, 0, n, buf);
        oput(E_NDATA, k->addr, ev->notify_rx.attr_handle, 0, 0, buf, n);
        return 0;
    }
    default:
        return 0;
    }
}

/* ------------------------------------------------------------------ host-thread commands */
typedef struct { struct ble_npl_event ev; uint8_t kind; uint64_t addr; uint8_t addr_type; op_t op; } cmd_t;
enum { C_CONNECT, C_DISCONNECT, C_OP, C_PAIR, C_UNPAIR };

static void cmd_run(struct ble_npl_event *e)
{
    cmd_t *c = ble_npl_event_get_arg(e);
    link_t *l = lfind(c->addr);
    switch (c->kind) {
    case C_CONNECT: {
        if (l || !esphome_ble_proxy_is_running()) { oput(E_CONN, c->addr, 0, l ? GATT_ERR_BUSY : GATT_ERR_FAIL, 0, NULL, 0); break; }
        unsigned n = 0; for (int i = 0; i < GATT_MAX_CONN; i++) if (s_l[i].used) n++;
        if (n >= s_limit) { oput(E_CONN, c->addr, 0, GATT_ERR_BUSY, 0, NULL, 0); break; }
        for (int i = 0; i < GATT_MAX_CONN; i++) if (!s_l[i].used) { l = &s_l[i]; break; }
        if (!l) { oput(E_CONN, c->addr, 0, GATT_ERR_BUSY, 0, NULL, 0); break; }
        memset(l, 0, sizeof *l);
        l->used = true; l->addr = c->addr; l->addr_type = c->addr_type; l->conn = BLE_HS_CONN_HANDLE_NONE;
        l->connecting = true; s_connecting++;
        s_used = n + 1;
        esphome_ble_scan_pause();
        int rc = ble_hs_id_infer_auto(0, &s_own_type);
        if (!rc) rc = do_connect(l);
        if (rc) conn_failed(l, rc);
        break;
    }
    case C_DISCONNECT:
        if (!l) break;
        l->local_disc = true;
        if (l->conn == BLE_HS_CONN_HANDLE_NONE) { if (ble_gap_conn_cancel() != 0) { connecting_done(l); lfree(l); } }
        else if (ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM) != 0) { connecting_done(l); lfree(l); }
        break;
    case C_PAIR: {
        int rc = (l && l->reported) ? ble_gap_security_initiate(l->conn) : BLE_HS_ENOTCONN;
        if (rc == 0) l->pairing = true;
        else if (rc == BLE_HS_EALREADY) oput(E_PAIR, c->addr, 0, 0, 0, NULL, 0);
        else oput(E_PAIR, c->addr, 0, GATT_ERR_FAIL, 0, NULL, 0);
        break;
    }
    case C_UNPAIR: {
        uint8_t v[6]; mac_to(c->addr, v);
        ble_addr_t a = {.type = c->addr_type}; memcpy(a.val, v, 6);
        int rc = ble_store_util_delete_peer(&a);
        if (rc != 0 && c->addr_type == 0) { a.type = 1; rc = ble_store_util_delete_peer(&a); }
        oput(E_UNPAIR, c->addr, 0, rc == 0 || rc == BLE_HS_ENOENT ? 0 : GATT_ERR_FAIL, 0, NULL, 0);
        break;
    }
    case C_OP:
        if (!l || !l->reported) { oput(E_ERR, c->addr, c->op.handle, GATT_ERR_NOT_CONNECTED, 0, NULL, 0); free(c->op.data); break; }
        enqueue(l, &c->op);
        break;
    }
    free(c);
}

static int post(uint8_t kind, uint64_t addr, uint8_t type, const op_t *op)
{
    cmd_t *c = calloc(1, sizeof *c);
    if (!c) return GATT_ERR_FAIL;
    c->kind = kind; c->addr = addr; c->addr_type = type;
    if (op) c->op = *op;
    ble_npl_event_init(&c->ev, cmd_run, c);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &c->ev);
    return 0;
}

/* ------------------------------------------------------------------ vtable */
static void set_events(void *c, const gatt_events_t *ev) { (void)c; s_ev = *ev; }
static unsigned limit_(void *c) { (void)c; return s_limit; }

static int connect_(void *c, uint64_t addr, uint8_t type, bool cache)
{
    (void)c; (void)cache;
    if (!esphome_ble_proxy_is_running()) return GATT_ERR_FAIL;
    if (esp_get_free_heap_size() < HEAP_MIN_FREE || heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < HEAP_MIN_BLOCK) {
        ESP_LOGW(TAG, "connect refused: low heap (free %u, largest %u)", (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        return GATT_ERR_FAIL;
    }
    if (type > 1) type = (uint8_t)(type & 1);   /* 2/3 (resolvable variants) -> public/random identity */
    return post(C_CONNECT, addr, type, NULL);
}
static void disconnect_(void *c, uint64_t addr) { (void)c; post(C_DISCONNECT, addr, 0, NULL); }
static int op_post(uint64_t addr, op_t *o)
{
    int r = post(C_OP, addr, 0, o);
    if (r) free(o->data);
    return r;
}
static int get_services(void *c, uint64_t addr) { (void)c; op_t o = {.kind = OP_SERVICES}; return op_post(addr, &o); }
static int read_(void *c, uint64_t addr, uint16_t h, bool desc) { (void)c; op_t o = {.kind = OP_READ, .handle = h, .desc = desc}; return op_post(addr, &o); }
static int write_(void *c, uint64_t addr, uint16_t h, const uint8_t *d, size_t len, bool resp, bool desc)
{
    (void)c;
    if (len > API_GATT_DATA_MAX) return GATT_ERR_FAIL;
    op_t o = {.kind = OP_WRITE, .handle = h, .resp = resp, .desc = desc, .len = (uint16_t)len};
    o.data = malloc(len ? len : 1);
    if (!o.data) return GATT_ERR_FAIL;
    memcpy(o.data, d, len);
    return op_post(addr, &o);
}
static int notify_(void *c, uint64_t addr, uint16_t h, bool en) { (void)c; op_t o = {.kind = OP_NOTIFY, .handle = h, .enable = en}; return op_post(addr, &o); }
static int pair_(void *c, uint64_t a) { (void)c; return post(C_PAIR, a, 0, NULL); }
static int unpair_(void *c, uint64_t a) { (void)c; return post(C_UNPAIR, a, 0, NULL); }
/* no GATT cache is kept (services are rediscovered on every request): nothing to clear */
static int clear_cache_(void *c, uint64_t a) { (void)c; oput(E_CLEAR, a, 0, 0, 0, NULL, 0); return 0; }

static void reset_links(void)
{
    /* host stopped (scanner restart): every link is gone */
    for (int i = 0; i < GATT_MAX_CONN; i++) if (s_l[i].used) {
        if (s_l[i].reported) s_ev.on_disconnected(s_ev.ctx, s_l[i].addr, 0x16);
        else s_ev.on_connected(s_ev.ctx, s_l[i].addr, GATT_ERR_FAIL, 0);
        lfree(&s_l[i]);
    }
    s_connecting = 0;
}

static void poll_(void *c, uint32_t now)
{
    (void)c; (void)now;
    if (!esphome_ble_proxy_is_running() && s_used) reset_links();
    for (;;) {
        oev_t e;
        portENTER_CRITICAL(&s_mux);
        bool have = s_on > 0;
        if (have) { e = s_out[s_oh]; s_oh = (s_oh + 1) % OUTQ_N; s_on--; }
        portEXIT_CRITICAL(&s_mux);
        if (!have) break;
        switch (e.kind) {
        case E_CONN: if (e.v == 0) s_ev.on_connected(s_ev.ctx, e.addr, 0, e.mtu); else s_ev.on_connected(s_ev.ctx, e.addr, e.v, 0); break;
        case E_DISC: s_ev.on_disconnected(s_ev.ctx, e.addr, e.v); break;
        case E_SVC: s_ev.on_services_chunk(s_ev.ctx, e.addr, (api_gatt_service_t *)e.data); break;
        case E_SVC_DONE: s_ev.on_services_done(s_ev.ctx, e.addr, 0); break;
        case E_READ: s_ev.on_read(s_ev.ctx, e.addr, e.handle, e.data, e.len); break;
        case E_WRITE: s_ev.on_write(s_ev.ctx, e.addr, e.handle); break;
        case E_NSET: s_ev.on_notify_set(s_ev.ctx, e.addr, e.handle); break;
        case E_NDATA: s_ev.on_notify_data(s_ev.ctx, e.addr, e.handle, e.data, e.len); break;
        case E_ERR: s_ev.on_error(s_ev.ctx, e.addr, e.handle, e.v); break;
        case E_PAIR: s_ev.on_pairing(s_ev.ctx, e.addr, e.v == 0, e.v); break;
        case E_UNPAIR: s_ev.on_unpairing(s_ev.ctx, e.addr, e.v == 0, e.v); break;
        case E_CLEAR: s_ev.on_clear_cache(s_ev.ctx, e.addr, true, 0); break;
        }
        free(e.data);
    }
}

static const gatt_backend_t s_be = {
    .ctx = NULL, .set_events = set_events, .limit = limit_, .connect = connect_, .disconnect = disconnect_,
    .get_services = get_services, .read = read_, .write = write_, .notify = notify_,
    .pair = pair_, .unpair = unpair_, .clear_cache = clear_cache_, .poll = poll_,
};

const gatt_backend_t *gatt_nimble_get(unsigned max_conn)
{
    if (max_conn < 1) max_conn = 1;
    if (max_conn > 3) max_conn = 3;
    if (max_conn > GATT_MAX_CONN) max_conn = GATT_MAX_CONN;
    s_limit = max_conn;
    for (int i = 0; i < GATT_MAX_CONN; i++) s_l[i].conn = BLE_HS_CONN_HANDLE_NONE;
    return &s_be;
}
unsigned gatt_nimble_used(void) { return s_used; }
unsigned gatt_nimble_limit(void) { return s_limit; }
