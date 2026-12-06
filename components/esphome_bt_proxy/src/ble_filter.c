#include "ble_filter.h"
#include <string.h>

void bf_init(bf_ctx_t *c, const bf_cfg_t *cfg)
{
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    if (c->cfg.batch_max == 0 || c->cfg.batch_max > BF_MAX_BATCH) c->cfg.batch_max = BF_MAX_BATCH;
    if (c->cfg.allow_n > BF_MAX_LIST) c->cfg.allow_n = BF_MAX_LIST;
    if (c->cfg.deny_n > BF_MAX_LIST) c->cfg.deny_n = BF_MAX_LIST;
}

static bool in_list(const uint64_t *l, uint8_t n, uint64_t a)
{
    for (uint8_t i = 0; i < n; i++) if (l[i] == a) return true;
    return false;
}

static uint32_t fnv(const uint8_t *d, uint8_t n)
{
    uint32_t h = 2166136261u;
    for (uint8_t i = 0; i < n; i++) { h ^= d[i]; h *= 16777619u; }
    return h;
}

bool bf_accept(bf_ctx_t *c, const bf_adv_t *a, uint32_t now)
{
    const bf_cfg_t *g = &c->cfg;
    c->now_ms = now;
    c->cnt.seen++;
    if (in_list(g->deny, g->deny_n, a->addr) ||
        (g->allow_n && !in_list(g->allow, g->allow_n, a->addr))) {
        c->cnt.dropped_list++; return false;
    }
    if (a->rssi < g->rssi_min) { c->cnt.dropped_rssi++; return false; }

    bf_dd_t *slot = NULL;
    uint32_t h = 0;
    if (g->dedupe_ms) {
        uint8_t len = a->len > BF_ADV_MAX ? BF_ADV_MAX : a->len;
        h = fnv(a->data, len);
        bf_dd_t *set = &c->dd[(((uint32_t)a->addr ^ (uint32_t)(a->addr >> 24) ^ h) % BF_DEDUPE_SETS) * BF_DEDUPE_WAYS];
        uint32_t best_age = 0;
        for (int i = 0; i < BF_DEDUPE_WAYS; i++) {
            bf_dd_t *e = &set[i];
            uint32_t age = e->used ? (uint32_t)(now - e->ts) : UINT32_MAX;
            if (e->used && e->addr == a->addr && e->hash == h) {
                if (age < g->dedupe_ms) { c->cnt.dropped_dedupe++; return false; }
                slot = e; break;
            }
            if (!slot || age > best_age) { slot = e; best_age = age; }
        }
    }
    if (g->rate_max) {
        uint32_t cap = (uint32_t)g->rate_max * 1000u;
        if (!c->rate_init) { c->rate_init = true; c->tokens_milli = cap; }
        else {
            uint32_t el = now - c->rate_ts;
            if (el > 1000) el = 1000;
            c->tokens_milli += el * g->rate_max;
            if (c->tokens_milli > cap) c->tokens_milli = cap;
        }
        c->rate_ts = now;
        if (c->tokens_milli < 1000) { c->cnt.dropped_rate++; return false; }
        c->tokens_milli -= 1000;
    }
    if (slot) { slot->used = true; slot->addr = a->addr; slot->hash = h; slot->ts = now; }
    c->cnt.accepted++;
    return true;
}

bool bf_batch_add(bf_ctx_t *c, const bf_adv_t *a)
{
    if (c->batch_n >= c->cfg.batch_max) { c->cnt.dropped_overflow++; return true; }
    if (c->batch_n == 0) c->batch_first_ms = c->now_ms;
    c->batch[c->batch_n++] = *a;
    return c->batch_n >= c->cfg.batch_max;
}

bool bf_batch_due(const bf_ctx_t *c, uint32_t now)
{
    return c->batch_n > 0 && (uint32_t)(now - c->batch_first_ms) >= c->cfg.batch_ms;
}

void bf_batch_take(const bf_ctx_t *c, const bf_adv_t **out, uint8_t *count)
{
    *out = c->batch; *count = c->batch_n;
}

void bf_batch_clear(bf_ctx_t *c) { c->batch_n = 0; }

static int hexv(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

uint64_t bf_parse_mac(const char *s)
{
    if (!s) return BF_MAC_INVALID;
    uint64_t v = 0;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (s[i] != ':') return BF_MAC_INVALID; continue; }
        int h = hexv(s[i]);
        if (h < 0) return BF_MAC_INVALID;
        v = (v << 4) | (uint64_t)h;
    }
    return s[17] ? BF_MAC_INVALID : v;
}

int bf_parse_list(const char *s, uint64_t *out, int max)
{
    int n = 0;
    if (!s) return -1;
    while (*s) {
        while (*s == ',' || *s == ' ' || *s == ';' || *s == '\n') s++;
        if (!*s) break;
        char tok[18]; int l = 0;
        while (*s && *s != ',' && *s != ' ' && *s != ';' && *s != '\n') {
            if (l >= 17) return -1;
            tok[l++] = *s++;
        }
        tok[l] = 0;
        uint64_t m = bf_parse_mac(tok);
        if (m == BF_MAC_INVALID || n >= max) return -1;
        out[n++] = m;
    }
    return n;
}
