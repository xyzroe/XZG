#include "pb.h"
#include <string.h>

size_t pb_varint_size(uint64_t v)
{
    size_t n = 1;
    while (v >= 0x80) { v >>= 7; n++; }
    return n;
}

size_t pb_put_varint(uint8_t *buf, size_t cap, uint64_t v)
{
    size_t n = pb_varint_size(v), i = 0;
    if (n > cap) return 0;
    while (v >= 0x80) { buf[i++] = (uint8_t)(v | 0x80); v >>= 7; }
    buf[i++] = (uint8_t)v;
    return i;
}

size_t pb_get_varint(const uint8_t *buf, size_t len, uint64_t *out)
{
    uint64_t v = 0;
    for (size_t i = 0; i < len && i < 10; i++) {
        uint8_t b = buf[i];
        if (i == 9 && b > 1) return 0;
        v |= (uint64_t)(b & 0x7f) << (7 * i);
        if (!(b & 0x80)) { *out = v; return i + 1; }
    }
    return 0;
}

void pb_w_init(pb_writer_t *w, uint8_t *buf, size_t cap)
{
    w->buf = buf; w->cap = cap; w->len = 0; w->overflow = false;
}

static void w_raw(pb_writer_t *w, const void *p, size_t n)
{
    if (w->overflow) return;
    if (n > w->cap - w->len) { w->overflow = true; return; }
    if (n) memcpy(w->buf + w->len, p, n);
    w->len += n;
}

static void w_vi(pb_writer_t *w, uint64_t v)
{
    uint8_t t[10];
    size_t n = pb_put_varint(t, sizeof t, v);
    w_raw(w, t, n);
}

static void w_tag(pb_writer_t *w, uint32_t f, uint32_t wt)
{
    w_vi(w, ((uint64_t)f << 3) | wt);
}

void pb_w_varint(pb_writer_t *w, uint32_t f, uint64_t v) { w_tag(w, f, PB_VARINT); w_vi(w, v); }
void pb_w_sint32(pb_writer_t *w, uint32_t f, int32_t v)
{
    pb_w_varint(w, f, (uint32_t)(((uint32_t)v << 1) ^ (uint32_t)(v >> 31)));
}
void pb_w_sint64(pb_writer_t *w, uint32_t f, int64_t v)
{
    pb_w_varint(w, f, ((uint64_t)v << 1) ^ (uint64_t)(v >> 63));
}
void pb_w_bool(pb_writer_t *w, uint32_t f, bool v) { pb_w_varint(w, f, v ? 1 : 0); }
void pb_w_fixed32(pb_writer_t *w, uint32_t f, uint32_t v)
{
    uint8_t t[4];
    for (int i = 0; i < 4; i++) t[i] = (uint8_t)(v >> (8 * i));
    w_tag(w, f, PB_FIXED32); w_raw(w, t, 4);
}
void pb_w_fixed64(pb_writer_t *w, uint32_t f, uint64_t v)
{
    uint8_t t[8];
    for (int i = 0; i < 8; i++) t[i] = (uint8_t)(v >> (8 * i));
    w_tag(w, f, PB_FIXED64); w_raw(w, t, 8);
}
void pb_w_float(pb_writer_t *w, uint32_t f, float v)
{
    uint32_t u; memcpy(&u, &v, 4); pb_w_fixed32(w, f, u);
}
void pb_w_bytes(pb_writer_t *w, uint32_t f, const void *p, size_t n)
{
    w_tag(w, f, PB_LEN); w_vi(w, n); w_raw(w, p, n);
}
void pb_w_string(pb_writer_t *w, uint32_t f, const char *s)
{
    pb_w_bytes(w, f, s, strlen(s));
}

size_t pb_w_begin(pb_writer_t *w, uint32_t f)
{
    w_tag(w, f, PB_LEN);
    size_t mark = w->len;
    static const uint8_t z[2] = {0x80, 0x00};
    w_raw(w, z, 2);
    return mark;
}

void pb_w_end(pb_writer_t *w, size_t mark)
{
    if (w->overflow) return;
    size_t body = mark + 2;
    size_t n = w->len - body;
    if (n >= 16384) { w->overflow = true; return; }
    size_t ls = pb_varint_size(n);
    if (ls == 1) {
        memmove(w->buf + mark + 1, w->buf + body, n);
        w->len -= 1;
    }
    pb_put_varint(w->buf + mark, 2, n);
    if (ls == 2) { w->buf[mark] = (uint8_t)((n & 0x7f) | 0x80); w->buf[mark + 1] = (uint8_t)(n >> 7); }
}

void pb_r_init(pb_reader_t *r, const uint8_t *buf, size_t len)
{
    r->buf = buf; r->len = len; r->pos = 0; r->error = false;
}

uint64_t pb_r_varint(pb_reader_t *r)
{
    uint64_t v = 0;
    if (r->error) return 0;
    size_t n = pb_get_varint(r->buf + r->pos, r->len - r->pos, &v);
    if (!n) { r->error = true; return 0; }
    r->pos += n;
    return v;
}

bool pb_r_next(pb_reader_t *r, uint32_t *field, uint32_t *wt)
{
    if (r->error || r->pos >= r->len) return false;
    uint64_t t = pb_r_varint(r);
    if (r->error) return false;
    if ((t >> 3) == 0 || (t >> 3) > 0x1fffffffu) { r->error = true; return false; }
    *field = (uint32_t)(t >> 3);
    *wt = (uint32_t)(t & 7);
    return true;
}

uint32_t pb_r_fixed32(pb_reader_t *r)
{
    uint32_t v = 0;
    if (r->error) return 0;
    if (r->len - r->pos < 4) { r->error = true; return 0; }
    for (int i = 0; i < 4; i++) v |= (uint32_t)r->buf[r->pos + i] << (8 * i);
    r->pos += 4;
    return v;
}

uint64_t pb_r_fixed64(pb_reader_t *r)
{
    uint64_t v = 0;
    if (r->error) return 0;
    if (r->len - r->pos < 8) { r->error = true; return 0; }
    for (int i = 0; i < 8; i++) v |= (uint64_t)r->buf[r->pos + i] << (8 * i);
    r->pos += 8;
    return v;
}

bool pb_r_bytes(pb_reader_t *r, const uint8_t **p, size_t *n)
{
    if (r->error) return false;
    uint64_t l = pb_r_varint(r);
    if (r->error) return false;
    if (l > r->len - r->pos) { r->error = true; return false; }
    *p = r->buf + r->pos;
    *n = (size_t)l;
    r->pos += (size_t)l;
    return true;
}

void pb_r_skip(pb_reader_t *r, uint32_t wt)
{
    const uint8_t *p; size_t n;
    switch (wt) {
    case PB_VARINT: (void)pb_r_varint(r); break;
    case PB_FIXED64: (void)pb_r_fixed64(r); break;
    case PB_LEN: (void)pb_r_bytes(r, &p, &n); break;
    case PB_FIXED32: (void)pb_r_fixed32(r); break;
    default: r->error = true;
    }
}
