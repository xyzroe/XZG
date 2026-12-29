// Z-Stack MT frame tap for a bridged UART with a host connected: lets the firmware slip one SREQ in between the host's
// frames and take its SRSP out of the radio->host stream (SRSPs come in request order: a FIFO records who sent each
// SREQ with the tapped command). Pure logic, host-tested in tools/test/mt_tap_test.c. Not thread-safe: the caller locks.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint8_t st, need, cmd0, cmd1; } mtp_t; // st 0 wait SOF, 1 len, 2 cmd0, 3 cmd1, 4 data + FCS

// one byte; true = a frame ended with it (cmd0/cmd1 valid)
static inline bool mtp_feed(mtp_t *p, uint8_t b)
{
    switch (p->st) {
    case 0: if (b == 0xFE) p->st = 1; return false;
    case 1: if (b > 250) { p->st = 0; return false; } p->need = (uint8_t)(b + 1); p->st = 2; return false;
    case 2: p->cmd0 = b; p->st = 3; return false;
    case 3: p->cmd1 = b; p->st = 4; return false;
    default: if (--p->need == 0) { p->st = 0; return true; } return false;
    }
}

typedef struct
{
    mtp_t tx, rx;
    uint8_t cmd0, cmd1; // tapped SREQ (e.g. 0x27 0x0A)
    uint8_t q, qn;      // FIFO of outstanding tapped SREQs, bit 0 = head: 1 = ours, 0 = the host's
    bool hold;          // rx: a frame is being held until complete
    int fn;
    uint8_t fb[256];
} mtap_t;

static inline void mtap_init(mtap_t *t, uint8_t cmd0, uint8_t cmd1) { memset(t, 0, sizeof(*t)); t->cmd0 = cmd0; t->cmd1 = cmd1; }
static inline void mtap_push(mtap_t *t, bool ours) { if (t->qn < 8) { t->q |= (uint8_t)((ours ? 1 : 0) << t->qn); t->qn++; } }
static inline bool mtap_idle_tx(const mtap_t *t) { return t->tx.st == 0; } // between two host frames

// host -> radio bytes (after they were written): track frames, record the host's tapped SREQs
static inline void mtap_tx(mtap_t *t, const uint8_t *d, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (mtp_feed(&t->tx, d[i]) && t->tx.cmd0 == t->cmd0 && t->tx.cmd1 == t->cmd1)
            mtap_push(t, false);
}

// radio -> host bytes: out gets what goes to the host (out size >= n + 256); *st = status of our SRSP (-1 none)
static inline size_t mtap_rx(mtap_t *t, const uint8_t *in, size_t n, uint8_t *out, int *st)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = in[i];
        if (!t->hold && (t->qn == 0 || t->rx.st != 0 || b != 0xFE)) { // pass through (no tap, mid-frame, noise)
            out[o++] = b;
            mtp_feed(&t->rx, b);
            continue;
        }
        if (!t->hold) { t->hold = true; t->fn = 0; }
        if (t->fn < (int)sizeof(t->fb)) t->fb[t->fn++] = b;
        if (!mtp_feed(&t->rx, b))
            continue;
        t->hold = false;
        bool rsp = t->rx.cmd0 == (uint8_t)((t->cmd0 & 0x1F) | 0x60) && t->rx.cmd1 == t->cmd1 && t->qn;
        bool ours = rsp && (t->q & 1);
        if (rsp) { t->q >>= 1; t->qn--; }
        if (ours) *st = t->fn > 4 ? t->fb[4] : 0xFF;
        else { memcpy(out + o, t->fb, (size_t)t->fn); o += (size_t)t->fn; }
    }
    return o;
}
