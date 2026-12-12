// See zb_trace.h.
#include "zb_trace.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "zb_port.h"

static const char *TAG = "zbtr";
#define KV_KEY "zbLogLvl"

typedef struct { uint32_t last_ms; uint16_t tokens, burst, rate; } bucket_t; // rate per second

static struct {
    bool loaded;
    volatile uint8_t level;
    bucket_t ev, fr;
    volatile uint32_t dropped, unreported;
} T = {.ev = {0, 40, 40, 20}, .fr = {0, 80, 80, 40}};

static void load(void)
{
    if (T.loaded)
        return;
    uint8_t v = ZB_TR_DEFAULT;
    if (!zb_kv_get(KV_KEY, &v, 1) || v > ZB_TR_FRAMES)
        v = ZB_TR_DEFAULT;
    T.level = v;
    T.loaded = true;
}

uint8_t zb_trace_level(void)
{
    load();
    return T.level;
}

bool zb_trace_set(uint8_t level, bool persist)
{
    if (level > ZB_TR_FRAMES)
        return false;
    T.loaded = true;
    T.level = level;
    ZB_LOGI(TAG, "level %u (%s)", level, level == 0 ? "off" : level == 1 ? "events" : "frames");
    return !persist || zb_kv_set(KV_KEY, &level, 1);
}

uint32_t zb_trace_dropped(void) { return T.dropped; }

static bool take(bucket_t *b)
{
    uint32_t now = zb_ms();
    uint32_t add = (now - b->last_ms) * b->rate / 1000;
    if (add) {
        b->tokens = b->tokens + add > b->burst ? b->burst : b->tokens + add;
        b->last_ms = now;
    }
    if (!b->tokens) {
        T.dropped++;
        T.unreported++;
        return false;
    }
    b->tokens--;
    return true;
}

static void emit(const char *line)
{
    uint32_t u = T.unreported;
    T.unreported = 0;
    if (u)
        ZB_LOGI(TAG, "%s (+%lu dropped)", line, (unsigned long)u);
    else
        ZB_LOGI(TAG, "%s", line);
}

void zb_trace_ev(const char *fmt, ...)
{
    if (zb_trace_level() < ZB_TR_EVENTS || !take(&T.ev))
        return;
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    emit(b);
}

char *zb_trace_hex(char *out, size_t out_sz, const uint8_t *d, unsigned len, unsigned max)
{
    size_t o = 0;
    unsigned n = len < max ? len : max;
    out[0] = 0;
    for (unsigned i = 0; i < n && o + 3 < out_sz; i++)
        o += snprintf(out + o, out_sz - o, "%02x", d[i]);
    if (n < len && o < out_sz)
        snprintf(out + o, out_sz - o, "..+%u", len - n);
    return out;
}

void zb_trace_frame(char dir, uint16_t cmd, const uint8_t *d, uint8_t len)
{
    if (zb_trace_level() < ZB_TR_FRAMES || !take(&T.fr))
        return;
    char h[ZB_TR_HEX_MAX * 2 + 12], b[120];
    snprintf(b, sizeof(b), "MT%c %04x [%u] %s", dir, cmd, len, zb_trace_hex(h, sizeof(h), d, len, ZB_TR_HEX_MAX));
    emit(b);
}

const char *zb_trace_txerr(uint8_t s)
{
    switch (s) {
    case 0x00: return "ok";
    case 0x01: return "failure";
    case 0x10: return "mem fail";
    case 0xB7: return "aps no ack";
    case 0xC2: return "nwk invalid request";
    case 0xCD: return "nwk no route";
    case 0xD0: return "nwk route error";
    case 0xE1: return "mac channel access fail";
    case 0xE9: return "mac no ack";
    case 0xF0: return "mac transaction expired";
    case 0xF1: return "mac transaction overflow";
    default: return "error";
    }
}
