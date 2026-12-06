#include "pb.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void test_vectors(void)
{
    uint8_t b[32]; pb_writer_t w;
    pb_w_init(&w, b, sizeof b);
    pb_w_varint(&w, 1, 150);
    CHECK(w.len == 3 && !memcmp(b, "\x08\x96\x01", 3));
    pb_w_init(&w, b, sizeof b);
    pb_w_string(&w, 2, "testing");
    CHECK(w.len == 9 && !memcmp(b, "\x12\x07testing", 9));
    pb_w_init(&w, b, sizeof b);
    pb_w_sint32(&w, 1, -1); pb_w_sint32(&w, 1, 1); pb_w_sint64(&w, 1, -2);
    CHECK(!memcmp(b, "\x08\x01\x08\x02\x08\x03", 6));
}

static void test_roundtrip(void)
{
    uint8_t b[128]; pb_writer_t w; pb_reader_t r;
    uint32_t f, wt; const uint8_t *p = NULL; size_t n = 0;
    pb_w_init(&w, b, sizeof b);
    pb_w_varint(&w, 1, UINT64_MAX);
    pb_w_bool(&w, 2, true);
    pb_w_fixed32(&w, 3, 0xdeadbeef);
    pb_w_fixed64(&w, 4, 0x0123456789abcdefULL);
    pb_w_float(&w, 5, 1.5f);
    pb_w_bytes(&w, 6, "\x01\x02\x03", 3);
    pb_w_sint32(&w, 7, INT32_MIN);
    pb_w_sint64(&w, 8, INT64_MIN);
    CHECK(!w.overflow);
    pb_r_init(&r, b, w.len);
    CHECK(pb_r_next(&r, &f, &wt) && f == 1 && wt == PB_VARINT && pb_r_varint(&r) == UINT64_MAX);
    CHECK(pb_r_next(&r, &f, &wt) && f == 2 && pb_r_varint(&r) == 1);
    CHECK(pb_r_next(&r, &f, &wt) && f == 3 && wt == PB_FIXED32 && pb_r_fixed32(&r) == 0xdeadbeef);
    CHECK(pb_r_next(&r, &f, &wt) && f == 4 && wt == PB_FIXED64 && pb_r_fixed64(&r) == 0x0123456789abcdefULL);
    CHECK(pb_r_next(&r, &f, &wt) && f == 5);
    { uint32_t u = pb_r_fixed32(&r); float fl; memcpy(&fl, &u, 4); CHECK(fl == 1.5f); }
    CHECK(pb_r_next(&r, &f, &wt) && f == 6 && wt == PB_LEN && pb_r_bytes(&r, &p, &n) && n == 3 && p == b + r.pos - 3);
    CHECK(pb_r_next(&r, &f, &wt) && f == 7); pb_r_skip(&r, wt);
    CHECK(pb_r_next(&r, &f, &wt) && f == 8); pb_r_skip(&r, wt);
    CHECK(!pb_r_next(&r, &f, &wt) && !r.error);
}

static void test_malformed(void)
{
    pb_reader_t r; uint32_t f, wt; const uint8_t *p = NULL; size_t n = 0; uint64_t v;
    static const uint8_t trunc[] = {0x08, 0x96};
    pb_r_init(&r, trunc, sizeof trunc);
    CHECK(pb_r_next(&r, &f, &wt)); pb_r_varint(&r); CHECK(r.error);
    CHECK(!pb_r_next(&r, &f, &wt));

    static const uint8_t over[] = {0x08,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x01};
    pb_r_init(&r, over, sizeof over);
    CHECK(pb_r_next(&r, &f, &wt)); pb_r_varint(&r); CHECK(r.error);
    CHECK(pb_get_varint(over + 1, sizeof over - 1, &v) == 0);
    static const uint8_t big10[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x02};
    CHECK(pb_get_varint(big10, sizeof big10, &v) == 0);
    CHECK(pb_get_varint(trunc + 1, 1, &v) == 0);
    CHECK(pb_get_varint(trunc, 0, &v) == 0);

    static const uint8_t lenbig[] = {0x12, 0x05, 'a', 'b'};
    pb_r_init(&r, lenbig, sizeof lenbig);
    CHECK(pb_r_next(&r, &f, &wt)); CHECK(!pb_r_bytes(&r, &p, &n)); CHECK(r.error);

    static const uint8_t lenhuge[] = {0x12, 0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f};
    pb_r_init(&r, lenhuge, sizeof lenhuge);
    CHECK(pb_r_next(&r, &f, &wt)); CHECK(!pb_r_bytes(&r, &p, &n)); CHECK(r.error);

    static const uint8_t f32[] = {0x1d, 1, 2, 3};
    pb_r_init(&r, f32, sizeof f32);
    CHECK(pb_r_next(&r, &f, &wt)); pb_r_fixed32(&r); CHECK(r.error);
    static const uint8_t f64[] = {0x21, 1, 2, 3, 4, 5, 6, 7};
    pb_r_init(&r, f64, sizeof f64);
    CHECK(pb_r_next(&r, &f, &wt)); pb_r_fixed64(&r); CHECK(r.error);

    static const uint8_t f0[] = {0x00, 0x01};
    pb_r_init(&r, f0, sizeof f0);
    CHECK(!pb_r_next(&r, &f, &wt) && r.error);
    static const uint8_t wt3[] = {0x0b};
    pb_r_init(&r, wt3, sizeof wt3);
    CHECK(pb_r_next(&r, &f, &wt) && wt == 3); pb_r_skip(&r, wt); CHECK(r.error);
}

static void test_overflow(void)
{
    uint8_t b[4]; pb_writer_t w;
    pb_w_init(&w, b, sizeof b);
    pb_w_string(&w, 1, "toolong");
    CHECK(w.overflow);
    size_t l = w.len;
    pb_w_varint(&w, 1, 1);
    CHECK(w.len == l);
    pb_w_init(&w, b, 0);
    pb_w_bool(&w, 1, true);
    CHECK(w.overflow && w.len == 0);
    CHECK(pb_put_varint(b, 1, 300) == 0);
    CHECK(pb_varint_size(0) == 1 && pb_varint_size(127) == 1 && pb_varint_size(128) == 2 &&
          pb_varint_size(UINT64_MAX) == 10);
}

static void test_nested(void)
{
    uint8_t b[512]; pb_writer_t w; pb_reader_t r, r2;
    uint32_t f, wt; const uint8_t *p = NULL; size_t n = 0;
    /* short inner */
    pb_w_init(&w, b, sizeof b);
    size_t m = pb_w_begin(&w, 3);
    pb_w_varint(&w, 1, 150);
    pb_w_end(&w, m);
    CHECK(w.len == 5 && !memcmp(b, "\x1a\x03\x08\x96\x01", 5));
    /* long inner (>=128) plus trailing field, nested twice */
    pb_w_init(&w, b, sizeof b);
    uint8_t blob[200]; memset(blob, 7, sizeof blob);
    m = pb_w_begin(&w, 1);
    size_t m2 = pb_w_begin(&w, 2);
    pb_w_bytes(&w, 1, blob, sizeof blob);
    pb_w_end(&w, m2);
    pb_w_end(&w, m);
    pb_w_varint(&w, 9, 5);
    CHECK(!w.overflow);
    pb_r_init(&r, b, w.len);
    CHECK(pb_r_next(&r, &f, &wt) && f == 1 && pb_r_bytes(&r, &p, &n));
    pb_r_init(&r2, p, n);
    CHECK(pb_r_next(&r2, &f, &wt) && f == 2 && pb_r_bytes(&r2, &p, &n));
    pb_r_init(&r2, p, n);
    CHECK(pb_r_next(&r2, &f, &wt) && f == 1 && pb_r_bytes(&r2, &p, &n) && n == 200 && p[0] == 7);
    CHECK(pb_r_next(&r, &f, &wt) && f == 9 && pb_r_varint(&r) == 5 && !pb_r_next(&r, &f, &wt) && !r.error);
    /* empty nested */
    pb_w_init(&w, b, sizeof b);
    m = pb_w_begin(&w, 1); pb_w_end(&w, m);
    CHECK(w.len == 2 && b[1] == 0);
    /* too large nested */
    static uint8_t big[20000]; static uint8_t bb[20100];
    pb_w_init(&w, bb, sizeof bb);
    m = pb_w_begin(&w, 1);
    pb_w_bytes(&w, 1, big, 16400);
    pb_w_end(&w, m);
    CHECK(w.overflow);
}

int main(void)
{
    test_vectors(); test_roundtrip(); test_malformed(); test_overflow(); test_nested();
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("pb: all tests passed\n");
    return 0;
}
