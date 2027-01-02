// cc -I main -o /tmp/websec_test tools/test/websec_test.c && /tmp/websec_test
#include <assert.h>
#include <stdio.h>
#include "utils/websec_logic.h"

static void ip(uint8_t *o, int n) { memset(o, 0, 16); o[15] = (uint8_t)n; }

int main(void)
{
    ws_lim_t l;
    uint8_t a[16], b[16];
    memset(&l, 0, sizeof(l));
    ip(a, 1); ip(b, 2);
    uint32_t t = 1000;
    for (int i = 0; i < 4; i++) { ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 0); t += 100; }
    ws_fail(&l, a, t);                       // 5th: block 30 s
    assert(ws_wait_s(&l, a, t) == 30);
    assert(ws_wait_s(&l, b, t) == 0);        // other address free
    assert(ws_wait_s(&l, a, t + 29001) == 1);
    assert(ws_wait_s(&l, a, t + 30000) == 0);
    t += 31000;
    ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 60);   // doubling
    t += 61000;
    ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 120);
    t += 121000;
    ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 240);
    t += 241000;
    ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 300);  // cap
    for (int i = 0; i < 300; i++) ws_fail(&l, a, t);
    assert(ws_wait_s(&l, a, t) == 300);
    t += 301000;                             // global block over too
    ws_ok(&l, a);                            // success resets
    assert(ws_wait_s(&l, a, t) == 0);
    ws_fail(&l, a, t); assert(ws_wait_s(&l, a, t) == 0);
    // eviction: 4 slots full, 5th address replaces the oldest
    memset(&l, 0, sizeof(l));
    for (int i = 1; i <= 4; i++) { uint8_t x[16]; ip(x, i); ws_fail(&l, x, 1000u * i); }
    uint8_t n5[16]; ip(n5, 9);
    ws_fail(&l, n5, 10000);
    uint8_t x1[16]; ip(x1, 1);
    assert(ws_find(&l, x1) == NULL && ws_find(&l, n5) != NULL);
    // timer wraparound: block set just before 2^32 is still active after it, and ends in time
    memset(&l, 0, sizeof(l));
    uint32_t w = 0xFFFFFFFFu - 5000u;
    for (int i = 0; i < 5; i++) ws_fail(&l, a, w);
    assert(ws_wait_s(&l, a, w) == 30);
    assert(ws_wait_s(&l, a, w + 20000u) == 10);   // wrapped past 0
    assert(ws_wait_s(&l, a, w + 30000u) == 0);
    // global: 20 failures from different addresses in a minute -> everybody waits 10 s
    memset(&l, 0, sizeof(l));
    for (int i = 0; i < 20; i++) { uint8_t x[16]; ip(x, i + 1); ws_fail(&l, x, 5000 + i * 100); }
    assert(ws_wait_s(&l, b, 7000) > 0 && ws_wait_s(&l, b, 7000) <= 10);
    assert(ws_wait_s(&l, b, 5000 + 1900 + 10000) == 0);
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
    return 0;
}
