#include "ash.h"
#include <string.h>
#include "utils/radio_parse.h"

size_t ash_encode(uint8_t ctrl, const uint8_t *body, size_t len, uint8_t *out, size_t out_sz)
{
    if (len > ASH_MAX_DATA || out_sz < (len + 3) * 2 + 1) // worst case: every byte escaped + flag
        return 0;
    uint8_t b[ASH_MAX_DATA + 1];
    b[0] = ctrl;
    if (len)
        memcpy(b + 1, body, len);
    ash_randomize(b + 1, len);
    return (size_t)ash_build(b, len + 1, out, out_sz);
}

bool ezsp_decode(ash_frame_t *f)
{
    if (!ash_is_data(f->ctrl) || f->len < 3)
        return false;
    ash_randomize(f->data, f->len);
    int off = 0;
    if (!ezsp_split(f->data, f->len, &f->seq, &f->fc, &f->id, &off) || off < 3 || off > f->len)
        return false;
    f->off = (uint8_t)off;
    return true;
}

void ash_parser_reset(ash_parser_t *p) { memset(p, 0, sizeof(*p)); }

static void deliver(ash_parser_t *p, ash_frame_cb cb, void *arg)
{
    // every frame carries a CRC, also ACK / NAK / RST (UG101: RST = C0 38 BC 7E, ACK(1) = 81 60 59 7E)
    if (p->n >= 3) {
        uint16_t rx = (uint16_t)(p->buf[p->n - 2] << 8 | p->buf[p->n - 1]);
        if (rx == ash_crc16(p->buf, p->n - 2)) {
            ash_frame_t f = {.ctrl = p->buf[0], .len = (uint8_t)(p->n - 3)};
            if (f.len)
                memcpy(f.data, p->buf + 1, f.len);
            cb(&f, arg);
        } else
            p->crc_err++;
    } else if (p->n)
        p->bad++;
    p->n = 0;
}

void ash_parser_feed(ash_parser_t *p, const uint8_t *d, size_t len, ash_frame_cb cb, void *arg)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = d[i];
        if (b == ASH_FLAG) {
            deliver(p, cb, arg);
            p->esc = false;
            continue;
        }
        if (b == ASH_XON || b == ASH_XOFF) // may appear anywhere, also inside an escape sequence
            continue;
        if (p->esc) {
            p->esc = false;
            if (!ash_reserved(b ^ 0x20)) { // not an escaped reserved byte: corrupt frame
                p->bad++;
                p->n = 0;
                continue;
            }
            b ^= 0x20;
        } else if (b == ASH_ESCAPE) {
            p->esc = true;
            continue;
        } else if (b == ASH_CANCEL) { // random data before a frame: a new frame starts after it
            p->n = 0;
            continue;
        } else if (b == ASH_SUBSTITUTE) { // frame replaced after an aborted escape
            p->bad++;
            p->n = 0;
            continue;
        }
        if (p->n >= sizeof(p->buf)) { // oversized frame: drop it
            p->bad++;
            p->n = 0;
            continue;
        }
        p->buf[p->n++] = b;
    }
}
