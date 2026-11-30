/* Fake GATT backend for host tests: one peripheral AA:BB:CC:00:00:01 (connects, services, read/write/notify),
 * AA:BB:CC:00:00:02 always fails to connect (status 133). Completions are queued and fired from poll(). */
#include <stdio.h>
#include <string.h>
#include "gatt_backend.h"

#define FAKE_OK_MAC   0xAABBCC000001ull
#define FAKE_FAIL_MAC 0xAABBCC000002ull
#define H_BATT_VAL 0x0005
#define H_CUSTOM_RW 0x0012
#define H_CUSTOM_CCCD 0x0013
#define H_CUSTOM_RO 0x0015
#define MAXQ 32

enum { A_CONNECT, A_SERVICES, A_READ, A_WRITE, A_NOTIFY_SET, A_PAIR, A_UNPAIR, A_CLEAR, A_ERROR };
typedef struct { bool used; uint32_t due; int act; uint64_t addr; uint16_t handle; bool desc, enable; int err; uint8_t len; uint8_t data[64]; } act_t;
typedef struct { bool used; uint64_t addr; bool notify; uint32_t next_ntf; uint8_t counter; } link_t;

static struct {
    gatt_events_t ev;
    act_t q[MAXQ];
    link_t link[GATT_MAX_CONN];
    uint32_t now;
    uint8_t rw[32]; uint8_t rw_len;
} F = {.rw = "hello", .rw_len = 5};

static link_t *find(uint64_t a) { for (int i = 0; i < GATT_MAX_CONN; i++) if (F.link[i].used && F.link[i].addr == a) return &F.link[i]; return NULL; }
static int sched(uint32_t delay, int act, uint64_t addr, uint16_t h) {
    for (int i = 0; i < MAXQ; i++) if (!F.q[i].used) {
        memset(&F.q[i], 0, sizeof F.q[i]);
        F.q[i].used = true; F.q[i].due = F.now + delay; F.q[i].act = act; F.q[i].addr = addr; F.q[i].handle = h;
        return i;
    }
    return -1;
}

static void set_events(void *c, const gatt_events_t *ev) { (void)c; F.ev = *ev; }
static unsigned limit(void *c) { (void)c; return 3; }
static int connect_(void *c, uint64_t addr, uint8_t t, bool cache) {
    (void)c; (void)t; (void)cache;
    return sched(150, A_CONNECT, addr, 0) < 0 ? -1 : 0;
}
static void disconnect_(void *c, uint64_t addr) {
    (void)c;
    link_t *l = find(addr);
    if (l) l->used = false;
    for (int i = 0; i < MAXQ; i++) if (F.q[i].used && F.q[i].addr == addr) F.q[i].used = false; /* cancel pending */
}
static int get_services(void *c, uint64_t addr) { (void)c; return sched(10, A_SERVICES, addr, 0) < 0 ? -1 : 0; }
static int read_(void *c, uint64_t addr, uint16_t h, bool desc) {
    (void)c;
    int i = sched(10, A_READ, addr, h);
    if (i < 0) return -1;
    F.q[i].desc = desc;
    return 0;
}
static int write_(void *c, uint64_t addr, uint16_t h, const uint8_t *d, size_t len, bool resp, bool desc) {
    (void)c;
    int i = sched(10, A_WRITE, addr, h);
    if (i < 0) return -1;
    F.q[i].desc = desc; F.q[i].enable = resp;
    F.q[i].len = (uint8_t)(len > sizeof F.q[i].data ? sizeof F.q[i].data : len);
    memcpy(F.q[i].data, d, F.q[i].len);
    return 0;
}
static int notify_(void *c, uint64_t addr, uint16_t h, bool en) {
    (void)c;
    int i = sched(10, A_NOTIFY_SET, addr, h);
    if (i < 0) return -1;
    F.q[i].enable = en;
    return 0;
}
static int simple(int act, uint64_t addr) { return sched(30, act, addr, 0) < 0 ? -1 : 0; }
static int pair_(void *c, uint64_t a) { (void)c; return simple(A_PAIR, a); }
static int unpair_(void *c, uint64_t a) { (void)c; return simple(A_UNPAIR, a); }
static int clear_(void *c, uint64_t a) { (void)c; return simple(A_CLEAR, a); }

static void add_char(api_gatt_service_t *s, const char *u, uint32_t h, uint32_t props, const char *du, uint32_t dh) {
    api_gatt_char_t *ch = &s->chars[s->n_chars++];
    memset(ch, 0, sizeof *ch);
    api_uuid_from_str(&ch->uuid, u); ch->handle = h; ch->properties = props;
    if (du) { api_uuid_from_str(&ch->descs[0].uuid, du); ch->descs[0].handle = dh; ch->n_descs = 1; }
}
static void send_services(uint64_t addr) {
    static api_gatt_service_t s;
    memset(&s, 0, sizeof s);
    api_uuid_from_str(&s.uuid, "1800"); s.handle = 1;
    add_char(&s, "2a00", 2, 0x02, NULL, 0);
    F.ev.on_services_chunk(F.ev.ctx, addr, &s);
    memset(&s, 0, sizeof s);
    api_uuid_from_str(&s.uuid, "180f"); s.handle = 3;
    add_char(&s, "2a19", H_BATT_VAL, 0x12, "2902", 6);
    F.ev.on_services_chunk(F.ev.ctx, addr, &s);
    memset(&s, 0, sizeof s);
    api_uuid_from_str(&s.uuid, "12345678-1234-5678-1234-56789abcdef0"); s.handle = 0x10;
    add_char(&s, "12345678-1234-5678-1234-56789abcdef1", H_CUSTOM_RW, 0x1a, "2902", H_CUSTOM_CCCD);
    add_char(&s, "12345678-1234-5678-1234-56789abcdef2", H_CUSTOM_RO, 0x02, NULL, 0);
    F.ev.on_services_chunk(F.ev.ctx, addr, &s);
    F.ev.on_services_done(F.ev.ctx, addr, 0);
}

static void run(act_t *a) {
    uint64_t addr = a->addr;
    link_t *l = find(addr);
    if (a->act == A_CONNECT) {
        if (addr != FAKE_OK_MAC) { F.ev.on_connected(F.ev.ctx, addr, 133, 0); return; }
        for (int i = 0; i < GATT_MAX_CONN; i++) if (!F.link[i].used) {
            memset(&F.link[i], 0, sizeof F.link[i]);
            F.link[i].used = true; F.link[i].addr = addr;
            F.ev.on_connected(F.ev.ctx, addr, 0, 247);
            return;
        }
        F.ev.on_connected(F.ev.ctx, addr, 132, 0);
        return;
    }
    if (!l) return; /* link gone */
    switch (a->act) {
    case A_SERVICES: send_services(addr); break;
    case A_READ:
        if (a->desc && a->handle == H_CUSTOM_CCCD) { uint8_t v[2] = {l->notify ? 1 : 0, 0}; F.ev.on_read(F.ev.ctx, addr, a->handle, v, 2); }
        else if (a->handle == H_CUSTOM_RW) F.ev.on_read(F.ev.ctx, addr, a->handle, F.rw, F.rw_len);
        else if (a->handle == H_CUSTOM_RO) F.ev.on_read(F.ev.ctx, addr, a->handle, (const uint8_t *)"fake-ro", 7);
        else if (a->handle == H_BATT_VAL) { uint8_t v = 87; F.ev.on_read(F.ev.ctx, addr, a->handle, &v, 1); }
        else F.ev.on_error(F.ev.ctx, addr, a->handle, 1); /* invalid handle */
        break;
    case A_WRITE:
        if (a->desc && a->handle == H_CUSTOM_CCCD) { l->notify = a->data[0] & 1; l->next_ntf = F.now + 1000; F.ev.on_write(F.ev.ctx, addr, a->handle); }
        else if (a->handle == H_CUSTOM_RW) {
            F.rw_len = a->len > sizeof F.rw ? sizeof F.rw : a->len;
            memcpy(F.rw, a->data, F.rw_len);
            if (a->enable) F.ev.on_write(F.ev.ctx, addr, a->handle);
        } else F.ev.on_error(F.ev.ctx, addr, a->handle, 3); /* write not permitted */
        break;
    case A_NOTIFY_SET:
        if (a->handle != H_CUSTOM_RW && a->handle != H_BATT_VAL) { F.ev.on_error(F.ev.ctx, addr, a->handle, 1); break; }
        if (a->handle == H_CUSTOM_RW) { l->notify = a->enable; l->next_ntf = F.now + 1000; }
        F.ev.on_notify_set(F.ev.ctx, addr, a->handle);
        break;
    case A_PAIR: F.ev.on_pairing(F.ev.ctx, addr, true, 0); break;
    default: break;
    }
}

static void poll_(void *c, uint32_t now) {
    (void)c;
    F.now = now;
    for (int i = 0; i < MAXQ; i++) {
        if (!F.q[i].used || (int32_t)(now - F.q[i].due) < 0) continue;
        act_t a = F.q[i];
        F.q[i].used = false;
        if (a.act == A_UNPAIR) F.ev.on_unpairing(F.ev.ctx, a.addr, true, 0);
        else if (a.act == A_CLEAR) F.ev.on_clear_cache(F.ev.ctx, a.addr, true, 0);
        else run(&a);
    }
    for (int i = 0; i < GATT_MAX_CONN; i++) {
        link_t *l = &F.link[i];
        if (l->used && l->notify && (int32_t)(now - l->next_ntf) >= 0) {
            l->next_ntf = now + 1000;
            uint8_t d[8] = {'n', 't', 'f', ':', ++l->counter};
            F.ev.on_notify_data(F.ev.ctx, l->addr, H_CUSTOM_RW, d, 5);
        }
    }
}

const gatt_backend_t *gatt_fake_backend(void) {
    static gatt_backend_t b = {NULL, set_events, limit, connect_, disconnect_, get_services, read_, write_, notify_, pair_, unpair_, clear_, poll_};
    return &b;
}
