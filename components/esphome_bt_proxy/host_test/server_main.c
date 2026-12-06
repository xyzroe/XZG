/* Host test server: api_server + synthetic adverts through the real filter/batch.
 * usage: server_main [--port P] [--rate ADV_PER_S] [--macs N] [--timeout-ms T] [--seconds S] [--key BASE64_PSK] [--fake-gatt] */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "api_server.h"
#include "entities.h"
#include <openssl/evp.h>

const gatt_backend_t *gatt_fake_backend(void);

static uint32_t now_ms(void *c) {
    (void)c;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}
static void logcb(void *c, const char *m) { (void)c; fprintf(stderr, "[srv] %s\n", m); }

static uint32_t g_mode = 1;
static void set_mode(void *c, uint32_t m) { (void)c; g_mode = m; }
static void get_state(void *c, api_scanner_state_resp_t *o) { (void)c; o->state = 2; o->mode = g_mode; o->configured_mode = g_mode; }
static void conn_free(void *c, api_conn_free_resp_t *o) { (void)c; o->free = 3; o->limit = 3; o->n_allocated = 0; }
static volatile sig_atomic_t g_stop;
static api_server_t srv;
static entities_t ents;
static bool g_scanning = true;
static uint32_t g_rate = 0;
static bool ent_scanning(void *c) { (void)c; return g_scanning; }
static void ent_set(void *c, bool on) { (void)c; g_scanning = on; }
static float ent_rate(void *c) { (void)c; return (float)g_rate; }
static uint32_t ent_drop(void *c) { (void)c; return api_server_stats(&srv)->advs_dropped; }
static uint32_t ent_conns(void *c) { (void)c; return 1; }
static uint32_t ent_heap(void *c) { (void)c; return 123 * 1024u; }
static uint32_t ent_clients(void *c) { (void)c; return api_server_client_count(&srv); }
static bool ent_running(void *c) { (void)c; return g_scanning; }
#ifdef API_SERVER_HAS_ENTITY_HOOKS
static int ent_push(void *c, uint16_t id, const uint8_t *b, size_t n) { (void)c; return api_server_push_state(&srv, id, b, n); }
#endif
static void onsig(int s) { (void)s; g_stop = 1; }

int main(int argc, char **argv) {
    int port = 6053, rate = 200, macs = 20, seconds = 0;
    unsigned tmo = 0;
    static uint8_t psk[32];
    const char *key = NULL;
    int fake_gatt = 0;
    for (int i = 1; i < argc; i += 2) {
        if (!strcmp(argv[i], "--fake-gatt")) { fake_gatt = 1; i--; continue; }
        if (i + 1 >= argc) break;
        if (!strcmp(argv[i], "--port")) port = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--rate")) rate = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--macs")) macs = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--timeout-ms")) tmo = (unsigned)atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--key")) key = argv[i + 1];
        else if (!strcmp(argv[i], "--seconds")) seconds = atoi(argv[i + 1]);
    }
    signal(SIGINT, onsig); signal(SIGTERM, onsig); signal(SIGPIPE, SIG_IGN);
    api_server_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.port = (uint16_t)port; cfg.name = "host-proxy"; cfg.server_info = "xzg host test";
    cfg.mac_address = "AA:BB:CC:DD:EE:01"; cfg.model = "host"; cfg.manufacturer = "xzg";
    cfg.esphome_version = "2025.1.0"; cfg.bluetooth_mac_address = "AA:BB:CC:DD:EE:02";
    cfg.bluetooth_proxy_feature_flags = 0x1 | 0x2 | 0x4 | 0x20; /* passive, active, remote conn, raw */
    cfg.client_timeout_ms = tmo;
    if (fake_gatt) { cfg.gatt = gatt_fake_backend(); cfg.bluetooth_proxy_feature_flags |= 0x8 | 0x10; /* pairing, cache clearing */ }
    if (key) {
        if (EVP_DecodeBlock(psk, (const unsigned char *)key, (int)strlen(key)) != 33 || strlen(key) != 44) { fprintf(stderr, "bad --key (base64 of 32 bytes)\n"); return 1; }
        cfg.noise_psk = psk;
    }
    cfg.plat.now_ms = now_ms; cfg.plat.log = logcb;
    {
        entities_cfg_t ec;
        memset(&ec, 0, sizeof ec);
        ec.get_scanning = ent_scanning; ec.set_scanning = ent_set; ec.adverts_per_s = ent_rate;
        ec.adverts_dropped = ent_drop; ec.active_connections = ent_conns; ec.free_heap_bytes = ent_heap;
        ec.clients = ent_clients; ec.scanner_running = ent_running; ec.now_ms = now_ms;
#ifdef API_SERVER_HAS_ENTITY_HOOKS
        ec.push = ent_push;
        cfg.cb.unhandled_msg = entities_handle_msg;
#endif
        entities_init(&ents, &ec);
    }
    cfg.cb_ctx = &ents;
    cfg.cb.get_entity = entities_get_entity; cfg.cb.get_state = entities_get_state; cfg.cb.scanner_set_mode = set_mode;
    cfg.cb.scanner_get_state = get_state; cfg.cb.conn_free = conn_free;
    if (api_server_start(&srv, &cfg) < 0) { perror("start"); return 1; }
    printf("listening %u\n", api_server_port(&srv)); fflush(stdout);

    bf_cfg_t bc;
    memset(&bc, 0, sizeof bc);
    bc.rssi_min = -127; bc.batch_ms = 100; bc.batch_max = 16;
    static bf_ctx_t bf;
    bf_init(&bf, &bc);
    uint32_t start = now_ms(NULL), last_gen = start, last_stat = start, last_fake = start;
    double acc = 0;
    while (!g_stop && !(seconds && now_ms(NULL) - start > (uint32_t)seconds * 1000u)) {
        api_server_poll(&srv, 5);
        uint32_t t = now_ms(NULL);
        g_rate = g_scanning ? (uint32_t)rate : 0;
        entities_tick(&ents, t);
        acc += (double)rate * (t - last_gen) / 1000.0;
        last_gen = t;
        while (g_scanning && acc >= 1.0) {
            acc -= 1.0;
            bf_adv_t a;
            memset(&a, 0, sizeof a);
            a.addr = 0xC0FFEE000000ull + (uint64_t)(rand() % macs);
            a.rssi = (int8_t)(-40 - rand() % 50);
            a.len = (uint8_t)(10 + rand() % 40);
            for (int k = 0; k < a.len; k++) a.data[k] = (uint8_t)rand();
            if (bf_accept(&bf, &a, t)) bf_batch_add(&bf, &a);
        }
        if (fake_gatt && t - last_fake >= 200) { /* the fake peripheral advertises (HA/bleak needs to "see" it) */
            last_fake = t;
            static const uint8_t ad[] = {2, 0x01, 0x06, 9, 0x09, 'F', 'a', 'k', 'e', 'G', 'A', 'T', 'T'};
            bf_adv_t a;
            memset(&a, 0, sizeof a);
            a.addr = 0xAABBCC000001ull; a.rssi = -50; a.len = sizeof ad; memcpy(a.data, ad, sizeof ad);
            if (bf_accept(&bf, &a, t)) bf_batch_add(&bf, &a);
        }
        if (bf.batch_n && (bf_batch_due(&bf, t) || bf.batch_n >= 16)) {
            const bf_adv_t *o; uint8_t n;
            bf_batch_take(&bf, &o, &n);
            api_server_push_raw_adverts(&srv, o, n);
            bf_batch_clear(&bf);
        }
        if (t - last_stat > 5000) {
            last_stat = t;
            const api_server_stats_t *s = api_server_stats(&srv);
            fprintf(stderr, "[stat] clients=%u acc=%u sent=%u dropped=%u unk=%u to=%u\n", api_server_client_count(&srv),
                    s->accepted, s->advs_sent, s->advs_dropped, s->unknown_msgs, s->timeouts);
        }
    }
    const api_server_stats_t *s = api_server_stats(&srv);
    fprintf(stderr, "[final] accepted=%u closed=%u advs_sent=%u advs_dropped=%u overflow_closed=%u timeouts=%u\n",
            s->accepted, s->closed, s->advs_sent, s->advs_dropped, s->tx_overflow_closed, s->timeouts);
    api_server_stop(&srv);
    return 0;
}
