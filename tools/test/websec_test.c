// cc -I main -o /tmp/websec_test tools/test/websec_test.c && /tmp/websec_test
#include <assert.h>
#include <stdio.h>
#include "utils/websec_logic.h"

static void ip(uint8_t *o, int n) { memset(o, 0, 16); o[15] = (uint8_t)n; }
// v4-style test addresses are used as their own key; these wrappers keep the #406 tests readable
static void F(ws_lim_t *l, const uint8_t *a, uint32_t t) { ws_fail(l, a, a, t); }
static uint32_t W(ws_lim_t *l, const uint8_t *a, uint32_t t) { return ws_wait_s(l, a, a, t); }

int main(void)
{
    ws_lim_t l;
    uint8_t a[16], b[16];
    memset(&l, 0, sizeof(l));
    ip(a, 1); ip(b, 2);
    uint32_t t = 1000;
    for (int i = 0; i < 4; i++) { F(&l, a, t); assert(W(&l, a, t) == 0); t += 100; }
    F(&l, a, t);                       // 5th: block 30 s
    assert(W(&l, a, t) == 30);
    assert(W(&l, b, t) == 0);        // other address free
    assert(W(&l, a, t + 29001) == 1);
    assert(W(&l, a, t + 30000) == 0);
    t += 31000;
    F(&l, a, t); assert(W(&l, a, t) == 60);   // doubling
    t += 61000;
    F(&l, a, t); assert(W(&l, a, t) == 120);
    t += 121000;
    F(&l, a, t); assert(W(&l, a, t) == 240);
    t += 241000;
    F(&l, a, t); assert(W(&l, a, t) == 300);  // cap
    for (int i = 0; i < 300; i++) F(&l, a, t);
    assert(W(&l, a, t) == 300);
    t += 301000;                             // global block over too
    ws_ok(&l, a, a, t);                            // success resets
    assert(W(&l, a, t) == 0);
    F(&l, a, t); assert(W(&l, a, t) == 0);
    // eviction: 4 slots full, 5th address replaces the oldest
    memset(&l, 0, sizeof(l));
    for (int i = 1; i <= 4; i++) { uint8_t x[16]; ip(x, i); F(&l, x, 1000u * i); }
    uint8_t n5[16]; ip(n5, 9);
    F(&l, n5, 10000);
    uint8_t x1[16]; ip(x1, 1);
    assert(ws_find(&l, x1) == NULL && ws_find(&l, n5) != NULL);
    // timer wraparound: block set just before 2^32 is still active after it, and ends in time
    memset(&l, 0, sizeof(l));
    uint32_t w = 0xFFFFFFFFu - 5000u;
    for (int i = 0; i < 5; i++) F(&l, a, w);
    assert(W(&l, a, w) == 30);
    assert(W(&l, a, w + 20000u) == 10);   // wrapped past 0
    assert(W(&l, a, w + 30000u) == 0);
    // global: 20 failures from different addresses in a minute -> everybody waits 10 s
    memset(&l, 0, sizeof(l));
    for (int i = 0; i < 20; i++) { uint8_t x[16]; ip(x, i + 1); F(&l, x, 5000 + i * 100); }
    assert(W(&l, b, 7000) > 0 && W(&l, b, 7000) <= 10);
    assert(W(&l, b, 5000 + 1900 + 10000) == 0);
    // F1: trusted peers ignore the global block
    memset(&l, 0, sizeof(l));
    ip(a, 1);
    ws_ok(&l, a, a, 1000);
    for (int i = 0; i < 20; i++) { uint8_t x[16]; ip(x, 100 + i); F(&l, x, 5000 + i * 100); }
    assert(W(&l, b, 7000) > 0);                  // untrusted: blocked
    assert(W(&l, a, 7000) == 0);                 // trusted: Basic ok works
    assert(W(&l, b, 7000) > 0);                  // correct password from an untrusted peer stays refused
    // trusted peer failing 5 times loses trust, then bucket + global apply
    for (int i = 0; i < 4; i++) { F(&l, a, 7100); assert(W(&l, a, 7100) == 0); }
    F(&l, a, 7100);                              // 5th: trust dropped, counted normally
    assert(ws_tfind(&l, a) == NULL);
    assert(W(&l, a, 7100) > 0);
    // TTL, eviction, failures never insert
    memset(&l, 0, sizeof(l));
    ws_ok(&l, a, a, 1000);
    assert(ws_trusted(&l, a, 1000 + 86400u * 1000u - 1));
    assert(!ws_trusted(&l, a, 1000 + 86400u * 1000u));
    memset(&l, 0, sizeof(l));
    F(&l, a, 1000); F(&l, b, 1000);
    assert(ws_tfind(&l, a) == NULL && ws_tfind(&l, b) == NULL);
    for (int i = 1; i <= 4; i++) { uint8_t x[16]; ip(x, i); ws_ok(&l, x, x, 1000u * i); }
    ip(n5, 9); ws_ok(&l, n5, n5, 9000);
    ip(x1, 1);
    assert(ws_tfind(&l, x1) == NULL && ws_tfind(&l, n5) != NULL);
    memset(&l, 0, sizeof(l));                    // TTL wrap-safe
    ws_ok(&l, a, a, 0xFFFFFF00u);
    assert(ws_trusted(&l, a, 1000));
    // F2: ws_key
    uint8_t k1[16], k2[16], g1[16] = {0x20,1,0x0d,0xb8,0,1,0,2,0,0,0,0,0,0,0,0xa}, g2[16] = {0x20,1,0x0d,0xb8,0,1,0,2,0xff,0xff,0,0,0,0,0,0xb};
    uint8_t g3[16] = {0x20,1,0x0d,0xb8,0,1,0,3,0,0,0,0,0,0,0,0xa}, l1[16] = {0xfe,0x80,[15]=1}, l2[16] = {0xfe,0x80,[15]=2};
    uint8_t m4[16] = {[10]=0xff,[11]=0xff,192,168,1,5}, u1[16] = {0xfd,0,[15]=7};
    ws_key(m4, k1); assert(memcmp(k1, m4, 16) == 0);
    ws_key(g1, k1); ws_key(g2, k2); assert(memcmp(k1, k2, 16) == 0 && k1[15] == 0);
    ws_key(g3, k2); assert(memcmp(k1, k2, 16) != 0);
    ws_key(l1, k1); ws_key(l2, k2); assert(memcmp(k1, l1, 16) == 0 && memcmp(k1, k2, 16) != 0);
    ws_key(u1, k1); assert(k1[15] == 0 && k1[0] == 0xfd);
    // /64 bucket: rotating addresses share it; a trusted full address in it is not blocked
    memset(&l, 0, sizeof(l));
    ws_ok(&l, g3, (ws_key(g3, k2), k2), 1000);   // trusted, same /64 as g3 below
    uint8_t g4[16], kk[16]; memcpy(g4, g3, 16);
    for (int i = 0; i < 5; i++) { g4[15] = (uint8_t)(0x40 + i); ws_key(g4, kk); ws_fail(&l, g4, kk, 2000); }
    g4[15] = 0x99; ws_key(g4, kk);
    assert(ws_wait_s(&l, g4, kk, 2000) > 0);     // whole /64 blocked
    ws_key(g3, kk);
    assert(ws_wait_s(&l, g3, kk, 2000) == 0);    // trusted full address free
    ws_ok(&l, g3, kk, 2100);                     // trusted success must not clear the shared /64 bucket
    g4[15] = 0x99; ws_key(g4, kk);
    assert(ws_wait_s(&l, g4, kk, 2100) > 0);
    // expired trust is forgotten (no revival after a 49-day ms wrap)
    memset(&l, 0, sizeof(l));
    ws_ok(&l, a, a, 1000);
    assert(!ws_trusted(&l, a, 1000 + 86400u * 1000u));
    assert(ws_tfind(&l, a) == NULL);
    // v4-mapped: a trusted IPv4 peer still resets its own bucket on success
    memset(&l, 0, sizeof(l));
    for (int i = 0; i < 3; i++) ws_fail(&l, m4, m4, 1000);
    ws_ok(&l, m4, m4, 1100);
    assert(ws_find(&l, m4) == NULL);
    // same origin
    assert(ws_same_origin(NULL, "1.2.3.4"));
    assert(ws_same_origin("", "1.2.3.4"));
    assert(ws_same_origin("http://1.2.3.4", "1.2.3.4"));
    assert(ws_same_origin("http://1.2.3.4:8080", "1.2.3.4:8080"));
    assert(!ws_same_origin("http://1.2.3.4:8080", "1.2.3.4"));
    assert(ws_same_origin("http://XZG.local", "xzg.local"));
    assert(ws_same_origin("http://[::1]:80", "[::1]:80"));
    assert(!ws_same_origin("http://evil", "1.2.3.4"));
    assert(!ws_same_origin("http://1.2.3.4.evil.com", "1.2.3.4"));
    assert(!ws_same_origin("null", "1.2.3.4"));
    assert(!ws_same_origin("http://1.2.3.4", NULL));
    puts("websec_test OK");
    // #420: saving General with the IP list off sends the disabled service checkboxes as "off"; the stored set stays
    assert(ws_acc_svc(1 | 8, false, false, false, false, 1, 2, 8) == (1 | 8));
    assert(ws_acc_svc(1, false, true, true, true, 1, 2, 8) == 1);
    assert(ws_acc_svc(1 | 8, true, false, true, false, 1, 2, 8) == 2); // list on: the form decides
    assert(ws_acc_svc(0, true, true, false, true, 1, 2, 8) == (1 | 8));
    // #443 header session token
    {
        static const char tab[3][33] = {"0123456789abcdef0123456789abcdef", "", "ffffffffffffffffffffffffffffffff"};
        const char *good = tab[0];
        assert(ws_sid_hdr_ok(good));
        assert(!ws_sid_hdr_ok(""));
        assert(!ws_sid_hdr_ok(NULL));
        assert(!ws_sid_hdr_ok("0123456789abcdef0123456789abcde"));    // 31
        assert(!ws_sid_hdr_ok("0123456789abcdef0123456789abcdef0"));  // 33
        assert(!ws_sid_hdr_ok("0123456789ABCDEF0123456789abcdef"));   // upper case
        assert(!ws_sid_hdr_ok(" 0123456789abcdef0123456789abcdef"));  // leading space
        assert(!ws_sid_hdr_ok("0123456789abcdef0123456789abcdeg"));   // non-hex
        assert(ws_sid_find(good, tab, 3) == 0);
        assert(ws_sid_find("ffffffffffffffffffffffffffffffff", tab, 3) == 2);
        assert(ws_sid_find("0123456789abcdef0123456789abcdee", tab, 3) == -1); // last char wrong
        assert(ws_sid_find("1123456789abcdef0123456789abcdef", tab, 3) == -1); // first char wrong
        assert(ws_sid_find("", tab, 3) == -1);            // never matches the empty slot
        assert(ws_sid_find("0123", tab, 3) == -1);        // prefix of a session id
        assert(!ws_sid_eq(good, ""));
        assert(!ws_sid_eq(NULL, good));
        assert(ws_sid_eq("0123456789abcdef0123456789abcdef; x=1", good)); // cookie: value followed by more cookies
        static const char empty[2][33] = {"", ""};
        assert(ws_sid_find("00000000000000000000000000000000", empty, 2) == -1); // no login yet: nothing matches
    }
    return 0;
}
