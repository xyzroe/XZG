#include "../src/frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { int n; uint16_t type[8]; size_t len[8]; uint8_t body[8][64]; } cap_t;
static void cb(void *ctx, const frame_t *f)
{
    cap_t *c = ctx;
    if (c->n < 8) {
        c->type[c->n] = f->type; c->len[c->n] = f->len;
        memcpy(c->body[c->n], f->body, f->len < 64 ? f->len : 64);
    }
    c->n++;
}

static const uint8_t hello[] = {0x00,0x08,0x01,0x0A,0x02,0x48,0x41,0x10,0x01,0x18,0x0A};

static void t_example(void)
{
    uint8_t out[32], b[64];
    const uint8_t body[] = {0x0A,0x02,0x48,0x41,0x10,0x01,0x18,0x0A};
    size_t n = frame_write_plain(1, body, 8, out, sizeof out);
    CHECK(n == sizeof hello && !memcmp(out, hello, n));
    CHECK(frame_write_plain(7, NULL, 0, out, 32) == 3 && out[0]==0 && out[1]==0 && out[2]==7);
    const uint8_t b3[] = {1,2,3};
    n = frame_write_plain(150, b3, 3, out, 32);
    CHECK(n == 7 && out[1]==3 && out[2]==0x96 && out[3]==1);
    CHECK(frame_write_plain(150, b3, 3, out, 6) == 0);
    frame_rx_t rx; cap_t c; memset(&c, 0, sizeof c);
    frame_rx_init(&rx, b, sizeof b, 64);
    CHECK(frame_rx_feed_all(&rx, hello, sizeof hello, cb, &c) == 0);
    CHECK(c.n == 1 && c.type[0] == 1 && c.len[0] == 8 && !memcmp(c.body[0], body, 8));
}

static void t_bytewise_b2b(void)
{
    uint8_t buf[128], b[64]; size_t n = 0;
    const uint8_t b3[] = {9,8,7};
    n += frame_write_plain(7, NULL, 0, buf + n, sizeof buf - n);
    n += frame_write_plain(150, b3, 3, buf + n, sizeof buf - n);
    n += frame_write_plain(1, hello + 3, 8, buf + n, sizeof buf - n);
    frame_rx_t rx; cap_t c; memset(&c, 0, sizeof c);
    frame_rx_init(&rx, b, sizeof b, 64);
    CHECK(frame_rx_feed_all(&rx, buf, n, cb, &c) == 0);
    CHECK(c.n == 3 && c.type[0]==7 && c.len[0]==0 && c.type[1]==150 && c.len[1]==3 && c.type[2]==1);
    memset(&c, 0, sizeof c);
    frame_rx_init(&rx, b, sizeof b, 64);
    for (size_t i = 0; i < n; i++) CHECK(frame_rx_feed_all(&rx, buf + i, 1, cb, &c) == 0);
    CHECK(c.n == 3 && c.len[2] == 8);
}

static void t_fuzz(void)
{
    static uint8_t stream[1 << 20], b[1536], body[1536];
    size_t n = 0; static uint16_t types[10000]; static size_t lens[10000];
    srand(1);
    for (int i = 0; i < 10000; i++) {
        size_t l = (size_t)(rand() % 3 == 0 ? rand() % 4 : rand() % 100);
        uint16_t t = (uint16_t)(rand() % 3 ? rand() % 200 : rand() % 65536);
        for (size_t k = 0; k < l; k++) body[k] = (uint8_t)(i + k);
        types[i] = t; lens[i] = l;
        size_t w = frame_write_plain(t, body, l, stream + n, sizeof stream - n);
        CHECK(w); n += w;
    }
    frame_rx_t rx; frame_rx_init(&rx, b, sizeof b, sizeof b);
    size_t pos = 0; int got = 0;
    while (pos < n) {
        size_t chunk = 1 + (size_t)(rand() % 40);
        if (chunk > n - pos) chunk = n - pos;
        const uint8_t *p = stream + pos; size_t left = chunk;
        while (left) {
            int r = frame_rx_feed(&rx, p, left);
            CHECK(r >= 0); if (r < 0) return;
            p += r; left -= (size_t)r;
            frame_t f;
            if (frame_rx_get(&rx, &f)) {
                CHECK(f.type == types[got] && f.len == lens[got]);
                for (size_t k = 0; k < f.len; k++) if (f.body[k] != (uint8_t)(got + k)) { CHECK(0); break; }
                got++; frame_rx_next(&rx);
            }
        }
        pos += chunk;
    }
    CHECK(got == 10000);
}

static void t_limits(void)
{
    uint8_t b[16], out[64], body[16] = {0};
    frame_rx_t rx; cap_t c;
    /* max size ok */
    memset(&c, 0, sizeof c); frame_rx_init(&rx, b, sizeof b, 16);
    size_t n = frame_write_plain(5, body, 16, out, sizeof out);
    CHECK(frame_rx_feed_all(&rx, out, n, cb, &c) == 0 && c.n == 1 && c.len[0] == 16);
    /* oversize */
    frame_rx_init(&rx, b, sizeof b, 15);
    CHECK(frame_rx_feed_all(&rx, out, n, cb, &c) == FRAME_ERR_OVERSIZE);
    CHECK(rx.state == FRAME_RX_ERROR && frame_rx_feed(&rx, out, 1) == FRAME_ERR_OVERSIZE);
    /* max_body clamped to cap */
    frame_rx_init(&rx, b, sizeof b, 9999);
    CHECK(rx.max_body == 16);
    /* bad prefix */
    const uint8_t bad[] = {0x01, 0x00, 0x00};
    frame_rx_init(&rx, b, sizeof b, 16);
    CHECK(frame_rx_feed(&rx, bad, 3) == FRAME_ERR_PREFIX);
    /* bad varints: overlong len, type > 65535 */
    const uint8_t ov[] = {0,0x80,0x80,0x80,0x80,0x80,0x01};
    frame_rx_init(&rx, b, sizeof b, 16);
    CHECK(frame_rx_feed(&rx, ov, sizeof ov) == FRAME_ERR_VARINT);
    const uint8_t bt[] = {0,0,0x80,0x80,0x04};
    frame_rx_init(&rx, b, sizeof b, 16);
    CHECK(frame_rx_feed(&rx, bt, sizeof bt) == FRAME_ERR_VARINT);
}

int main(void)
{
    t_example(); t_bytewise_b2b(); t_fuzz(); t_limits();
    printf(fails ? "FAILED %d\n" : "ALL OK\n", fails);
    return fails != 0;
}
