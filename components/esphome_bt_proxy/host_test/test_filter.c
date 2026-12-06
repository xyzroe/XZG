#include <stdio.h>
#include <string.h>
#include "../src/ble_filter.h"
static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); fails++; } } while (0)

static bf_cfg_t cfg0(void) { bf_cfg_t g; memset(&g, 0, sizeof g); g.rssi_min = -127; g.batch_max = 4; g.batch_ms = 100; return g; }
static bf_adv_t adv(uint64_t a, int8_t r, uint8_t b) { bf_adv_t x; memset(&x, 0, sizeof x); x.addr = a; x.rssi = r; x.len = 3; x.data[0] = b; return x; }

int main(void)
{
    static bf_ctx_t c; bf_cfg_t g; bf_adv_t a;
    /* rssi */
    g = cfg0(); g.rssi_min = -80; bf_init(&c, &g);
    a = adv(1, -81, 0); CHECK(!bf_accept(&c, &a, 0));
    a = adv(1, -80, 0); CHECK(bf_accept(&c, &a, 0));
    CHECK(c.cnt.dropped_rssi == 1 && c.cnt.accepted == 1 && c.cnt.seen == 2);
    /* lists */
    g = cfg0(); g.deny_n = 1; g.deny[0] = 5; bf_init(&c, &g);
    a = adv(5, 0, 0); CHECK(!bf_accept(&c, &a, 0)); a = adv(6, 0, 0); CHECK(bf_accept(&c, &a, 0));
    g = cfg0(); g.allow_n = 2; g.allow[0] = 7; g.allow[1] = 8; g.deny_n = 1; g.deny[0] = 8; bf_init(&c, &g);
    a = adv(7, 0, 0); CHECK(bf_accept(&c, &a, 0));
    a = adv(8, 0, 0); CHECK(!bf_accept(&c, &a, 0)); /* deny wins */
    a = adv(9, 0, 0); CHECK(!bf_accept(&c, &a, 0));
    CHECK(c.cnt.dropped_list == 2);
    /* dedupe + expiry */
    g = cfg0(); g.dedupe_ms = 1000; bf_init(&c, &g);
    a = adv(1, 0, 1); CHECK(bf_accept(&c, &a, 0)); CHECK(!bf_accept(&c, &a, 999));
    a = adv(1, 0, 2); CHECK(bf_accept(&c, &a, 500));  /* different payload */
    a = adv(1, 0, 1); CHECK(bf_accept(&c, &a, 1000)); /* expired */
    CHECK(!bf_accept(&c, &a, 1500)); CHECK(c.cnt.dropped_dedupe == 2);
    /* dedupe table pressure: LRU replace keeps working */
    g = cfg0(); g.dedupe_ms = 60000; bf_init(&c, &g);
    for (int i = 0; i < 500; i++) { a = adv(100 + i, 0, 0); CHECK(bf_accept(&c, &a, i)); }
    a = adv(599, 0, 0); CHECK(!bf_accept(&c, &a, 501));
    /* rate limit + refill */
    g = cfg0(); g.rate_max = 10; bf_init(&c, &g);
    int ok = 0; for (int i = 0; i < 30; i++) { a = adv(i, 0, 0); ok += bf_accept(&c, &a, 0); }
    CHECK(ok == 10); CHECK(c.cnt.dropped_rate == 20);
    ok = 0; for (int i = 0; i < 30; i++) { a = adv(i, 0, 0); ok += bf_accept(&c, &a, 500); }
    CHECK(ok == 5);
    ok = 0; for (int i = 0; i < 30; i++) { a = adv(i, 0, 0); ok += bf_accept(&c, &a, 5000); }
    CHECK(ok == 10); /* capped */
    /* rate-dropped is not recorded for dedupe */
    g = cfg0(); g.rate_max = 1; g.dedupe_ms = 10000; bf_init(&c, &g);
    a = adv(1, 0, 0); CHECK(bf_accept(&c, &a, 0));
    a = adv(2, 0, 0); CHECK(!bf_accept(&c, &a, 1)); CHECK(bf_accept(&c, &a, 1100));
    /* wraparound */
    g = cfg0(); g.dedupe_ms = 1000; g.rate_max = 2; bf_init(&c, &g);
    uint32_t t = 0xFFFFFF00u;
    a = adv(1, 0, 0); CHECK(bf_accept(&c, &a, t)); CHECK(!bf_accept(&c, &a, t + 500)); /* wraps */
    CHECK(bf_accept(&c, &a, t + 1100));
    /* parsing */
    CHECK(bf_parse_mac("AA:BB:CC:DD:EE:FF") == 0xAABBCCDDEEFFull);
    CHECK(bf_parse_mac("aa:bb:cc:dd:ee:01") == 0xAABBCCDDEE01ull);
    CHECK(bf_parse_mac("AA:BB:CC:DD:EE") == BF_MAC_INVALID);
    CHECK(bf_parse_mac("AA:BB:CC:DD:EE:FFF") == BF_MAC_INVALID);
    CHECK(bf_parse_mac("AA-BB-CC-DD-EE-FF") == BF_MAC_INVALID);
    CHECK(bf_parse_mac("GG:BB:CC:DD:EE:FF") == BF_MAC_INVALID);
    CHECK(bf_parse_mac("") == BF_MAC_INVALID && bf_parse_mac(NULL) == BF_MAC_INVALID);
    uint64_t l[2];
    CHECK(bf_parse_list("00:00:00:00:00:01, 00:00:00:00:00:02", l, 2) == 2 && l[1] == 2);
    CHECK(bf_parse_list("", l, 2) == 0);
    CHECK(bf_parse_list("00:00:00:00:00:01,xx", l, 2) == -1);
    CHECK(bf_parse_list("00:00:00:00:00:01,00:00:00:00:00:02,00:00:00:00:00:03", l, 2) == -1);
    /* batch */
    g = cfg0(); bf_init(&c, &g);
    const bf_adv_t *o; uint8_t n;
    CHECK(!bf_batch_due(&c, 1000));
    a = adv(1, 0, 0); bf_accept(&c, &a, 1000); CHECK(!bf_batch_add(&c, &a));
    CHECK(!bf_batch_due(&c, 1099)); CHECK(bf_batch_due(&c, 1100));
    for (int i = 2; i <= 3; i++) { a = adv(i, 0, 0); CHECK(!bf_batch_add(&c, &a)); }
    a = adv(4, 0, 0); CHECK(bf_batch_add(&c, &a));       /* full */
    a = adv(5, 0, 0); CHECK(bf_batch_add(&c, &a)); CHECK(c.cnt.dropped_overflow == 1);
    bf_batch_take(&c, &o, &n); CHECK(n == 4 && o[0].addr == 1 && o[3].addr == 4);
    bf_batch_clear(&c); bf_batch_take(&c, &o, &n); CHECK(n == 0); CHECK(!bf_batch_due(&c, 99999));
    /* batch due across wraparound */
    t = 0xFFFFFFF0u; a = adv(1, 0, 0); bf_accept(&c, &a, t); bf_batch_add(&c, &a);
    CHECK(!bf_batch_due(&c, t + 50)); CHECK(bf_batch_due(&c, t + 100));
    /* batch_max 0 -> 16 */
    g = cfg0(); g.batch_max = 0; bf_init(&c, &g); CHECK(c.cfg.batch_max == 16);

    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
