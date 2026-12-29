// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/mt_tap_test tools/test/mt_tap_test.c && /tmp/mt_tap_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "mt_tap.h"

static size_t fr(uint8_t *o, uint8_t c0, uint8_t c1, const uint8_t *d, uint8_t n)
{
    o[0] = 0xFE, o[1] = n, o[2] = c0, o[3] = c1;
    memcpy(o + 4, d, n);
    uint8_t x = 0;
    for (int i = 1; i < 4 + n; i++) x ^= o[i];
    o[4 + n] = x;
    return (size_t)n + 5;
}

int main(void)
{
    mtap_t t;
    uint8_t a[64], b[64], out[600], s[300];
    int st = -1;
    mtap_init(&t, 0x27, 0x0A);
    // no tap: bytes pass unchanged, tx tracking of a split host frame
    size_t n = fr(a, 0x21, 0x01, NULL, 0);
    mtap_tx(&t, a, 2);
    assert(!mtap_idle_tx(&t));
    mtap_tx(&t, a + 2, n - 2);
    assert(mtap_idle_tx(&t) && t.qn == 0);
    n = fr(a, 0x61, 0x01, (const uint8_t[]){0x59, 0x06}, 2);
    assert(mtap_rx(&t, a, n, out, &st) == n && !memcmp(out, a, n) && st == -1);

    // ours injected; radio sends an AREQ, then our SRSP (split), then a host SRSP: ours removed, rest intact
    mtap_push(&t, true);
    size_t k = 0;
    k += fr(s + k, 0x45, 0xC0, (const uint8_t[]){9}, 1);
    size_t ours_at = k;
    k += fr(s + k, 0x67, 0x0A, (const uint8_t[]){0}, 1);
    size_t host_at = k;
    k += fr(s + k, 0x61, 0x02, (const uint8_t[]){1, 2, 3}, 3);
    size_t o = mtap_rx(&t, s, 3, out, &st);
    o += mtap_rx(&t, s + 3, ours_at + 2 - 3, out + o, &st);
    assert(st == -1);
    o += mtap_rx(&t, s + ours_at + 2, k - ours_at - 2, out + o, &st);
    assert(st == 0 && t.qn == 0);
    assert(o == k - (host_at - ours_at));
    assert(!memcmp(out, s, ours_at) && !memcmp(out + ours_at, s + host_at, k - host_at));

    // host LED SREQ first, then ours: the first 670A goes to the host, the second (status 1) is ours
    st = -1;
    n = fr(a, 0x27, 0x0A, (const uint8_t[]){1, 1}, 2);
    mtap_tx(&t, a, n);
    mtap_push(&t, true);
    assert(t.qn == 2);
    k = fr(s, 0x67, 0x0A, (const uint8_t[]){0}, 1);
    size_t k2 = k + fr(s + k, 0x67, 0x0A, (const uint8_t[]){1}, 1);
    o = mtap_rx(&t, s, k2, out, &st);
    assert(o == k && !memcmp(out, s, k) && st == 1 && t.qn == 0);

    // tap armed while the radio is mid-frame: that frame passes through untouched
    st = -1;
    n = fr(b, 0x44, 0x81, (const uint8_t[]){1, 2, 3, 4}, 4);
    o = mtap_rx(&t, b, 5, out, &st);
    mtap_push(&t, true);
    o += mtap_rx(&t, b + 5, n - 5, out + o, &st);
    assert(o == n && !memcmp(out, b, n) && st == -1 && t.qn == 1);
    k = fr(s, 0x67, 0x0A, (const uint8_t[]){0}, 1);
    assert(mtap_rx(&t, s, k, out, &st) == 0 && st == 0);

    // noise outside frames passes; bad length resyncs
    st = -1;
    const uint8_t noise[] = {0x00, 0x11, 0xFE, 0xFF, 0x22};
    assert(mtap_rx(&t, noise, sizeof(noise), out, &st) == sizeof(noise) && !memcmp(out, noise, sizeof(noise)));
    printf("mt_tap_test: OK\n");
    return 0;
}
