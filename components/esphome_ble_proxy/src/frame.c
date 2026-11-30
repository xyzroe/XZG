#include "frame.h"
#include <string.h>

void frame_rx_init(frame_rx_t *rx, uint8_t *buf, size_t cap, size_t max_body)
{
    memset(rx, 0, sizeof(*rx));
    rx->buf = buf;
    rx->cap = cap;
    rx->max_body = max_body < cap ? max_body : cap;
    rx->state = FRAME_RX_PREFIX;
}

static int fail(frame_rx_t *rx, int e)
{
    rx->state = FRAME_RX_ERROR;
    rx->err = e;
    return e;
}

int frame_rx_feed(frame_rx_t *rx, const uint8_t *p, size_t len)
{
    size_t i = 0;
    if (rx->state == FRAME_RX_ERROR) return rx->err;
    while (i < len && rx->state != FRAME_RX_READY) {
        switch (rx->state) {
        case FRAME_RX_PREFIX:
            if (p[i] != 0x00) return fail(rx, FRAME_ERR_PREFIX);
            i++;
            rx->acc = 0; rx->shift = 0;
            rx->state = FRAME_RX_LEN;
            break;
        case FRAME_RX_LEN:
        case FRAME_RX_TYPE: {
            uint8_t b = p[i++];
            if (rx->shift >= 35 || (rx->shift == 28 && (b & 0x70)))
                return fail(rx, FRAME_ERR_VARINT);
            rx->acc |= (uint32_t)(b & 0x7f) << rx->shift;
            rx->shift += 7;
            if (b & 0x80) break;
            if (rx->state == FRAME_RX_LEN) {
                if (rx->acc > rx->max_body) return fail(rx, FRAME_ERR_OVERSIZE);
                rx->body_len = rx->acc;
                rx->acc = 0; rx->shift = 0;
                rx->state = FRAME_RX_TYPE;
            } else {
                if (rx->acc > 0xffff) return fail(rx, FRAME_ERR_VARINT);
                rx->type = rx->acc;
                rx->got = 0;
                rx->state = rx->body_len ? FRAME_RX_BODY : FRAME_RX_READY;
            }
            break;
        }
        case FRAME_RX_BODY: {
            size_t n = rx->body_len - rx->got;
            if (n > len - i) n = len - i;
            memcpy(rx->buf + rx->got, p + i, n);
            rx->got += n; i += n;
            if (rx->got == rx->body_len) rx->state = FRAME_RX_READY;
            break;
        }
        default:
            break;
        }
    }
    return (int)i;
}

int frame_rx_get(const frame_rx_t *rx, frame_t *f)
{
    if (rx->state != FRAME_RX_READY) return 0;
    f->type = (uint16_t)rx->type;
    f->body = rx->buf;
    f->len = rx->body_len;
    return 1;
}

void frame_rx_next(frame_rx_t *rx)
{
    if (rx->state == FRAME_RX_READY) rx->state = FRAME_RX_PREFIX;
}

int frame_rx_feed_all(frame_rx_t *rx, const uint8_t *p, size_t len, frame_cb_t cb, void *ctx)
{
    while (len) {
        int n = frame_rx_feed(rx, p, len);
        frame_t f;
        if (n < 0) return n;
        p += n; len -= (size_t)n;
        if (frame_rx_get(rx, &f)) {
            cb(ctx, &f);
            frame_rx_next(rx);
        }
    }
    return 0;
}

static size_t put_varint(uint8_t *o, uint32_t v)
{
    size_t n = 0;
    while (v >= 0x80) { o[n++] = (uint8_t)(v | 0x80); v >>= 7; }
    o[n++] = (uint8_t)v;
    return n;
}

size_t frame_write_plain(uint16_t type, const uint8_t *body, size_t len, uint8_t *out, size_t cap)
{
    uint8_t hdr[1 + 5 + 3];
    size_t h = 0;
    if (len > 0x0fffffff) return 0;
    hdr[h++] = 0x00;
    h += put_varint(hdr + h, (uint32_t)len);
    h += put_varint(hdr + h, type);
    if (cap < h + len) return 0;
    memcpy(out, hdr, h);
    if (len) memmove(out + h, body, len);
    return h + len;
}
