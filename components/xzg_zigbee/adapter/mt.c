#include "mt.h"
#include <string.h>

uint8_t mt_fcs(const uint8_t *p, size_t n)
{
    uint8_t x = 0;
    while (n--)
        x ^= *p++;
    return x;
}

size_t mt_encode(uint16_t cmd, const uint8_t *data, uint8_t len, uint8_t *out, size_t out_sz)
{
    if (len > MT_MAX_DATA || out_sz < (size_t)len + 5)
        return 0;
    out[0] = MT_SOF;
    out[1] = len;
    out[2] = cmd >> 8;
    out[3] = cmd & 0xFF;
    if (len)
        memcpy(out + 4, data, len);
    out[4 + len] = mt_fcs(out + 1, 3 + len);
    return 5 + len;
}

void mt_parser_reset(mt_parser_t *p) { memset(p, 0, sizeof(*p)); }

void mt_parser_feed(mt_parser_t *p, const uint8_t *data, size_t len, mt_frame_cb cb, void *arg)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        if (p->n == 0) {
            if (b != MT_SOF) {
                p->skipped++;
                continue;
            }
            p->buf[p->n++] = b;
            continue;
        }
        if (p->n == 1 && b > MT_MAX_DATA) { // impossible length: resync
            p->n = 0;
            p->skipped++;
            if (b == MT_SOF)
                p->buf[p->n++] = b;
            continue;
        }
        p->buf[p->n++] = b;
        if (p->n >= 5 && p->n == (uint16_t)p->buf[1] + 5) {
            uint8_t l = p->buf[1];
            if (mt_fcs(p->buf + 1, 3 + l) == p->buf[4 + l]) {
                mt_frame_t f;
                f.cmd = (uint16_t)(p->buf[2] << 8 | p->buf[3]);
                f.len = l;
                memcpy(f.data, p->buf + 4, l);
                if (cb)
                    cb(&f, arg);
            } else
                p->fcs_err++;
            p->n = 0;
        }
    }
}
