#ifndef WEBSEC_LOGIC_H
#define WEBSEC_LOGIC_H
// Pure logic of the web login protection (main/access.c, issue #406); host test tools/test/websec_test.c
//  - failed-login rate limit per peer address (RAM only, cleared by reboot)
//  - same-origin check of the Origin header against Host
#include <string.h>
#include <strings.h>
#include <stdbool.h>
#include <stdint.h>

#define WS_SLOTS 4
#define WS_FREE_TRIES 5          // failed tries before a block
#define WS_BLOCK_BASE_S 30u      // first block; doubles with every further failure
#define WS_BLOCK_MAX_S 300u
#define WS_GLOBAL_MAX 20         // failures from all addresses within WS_GLOBAL_WIN_S: ...
#define WS_GLOBAL_WIN_S 60u
#define WS_GLOBAL_BLOCK_S 10u    // ... then every try is refused for this long

typedef struct
{
    uint8_t ip[16];
    uint8_t fails;
    bool used;
    uint32_t until_ms; // blocked while (int32)(until_ms - now) > 0
    uint32_t last_ms;
} ws_slot_t;

typedef struct
{
    ws_slot_t s[WS_SLOTS];
    uint16_t gcount;
    uint32_t gstart_ms;
    uint32_t guntil_ms;
    bool gblock;
} ws_lim_t;

static inline bool ws_future(uint32_t t, uint32_t now) { return (int32_t)(t - now) > 0; }

static inline ws_slot_t *ws_find(ws_lim_t *l, const uint8_t ip[16])
{
    for (int i = 0; i < WS_SLOTS; i++)
        if (l->s[i].used && memcmp(l->s[i].ip, ip, 16) == 0)
            return &l->s[i];
    return NULL;
}

// Seconds the peer must wait (0 = may try). Global block counts for everybody.
static inline uint32_t ws_wait_s(ws_lim_t *l, const uint8_t ip[16], uint32_t now)
{
    uint32_t w = 0;
    if (l->gblock && ws_future(l->guntil_ms, now))
        w = (l->guntil_ms - now + 999) / 1000;
    ws_slot_t *s = ws_find(l, ip);
    if (s && ws_future(s->until_ms, now))
    {
        uint32_t x = (s->until_ms - now + 999) / 1000;
        if (x > w)
            w = x;
    }
    return w;
}

static inline uint32_t ws_block_s(uint8_t fails)
{
    if (fails < WS_FREE_TRIES)
        return 0;
    unsigned sh = fails - WS_FREE_TRIES;
    if (sh > 4)
        sh = 4;
    uint32_t b = WS_BLOCK_BASE_S << sh;
    return b > WS_BLOCK_MAX_S ? WS_BLOCK_MAX_S : b;
}

static inline void ws_fail(ws_lim_t *l, const uint8_t ip[16], uint32_t now)
{
    ws_slot_t *s = ws_find(l, ip);
    if (!s)
    {
        int v = 0; // free slot, else the oldest (largest age, wrap-safe)
        uint32_t best = 0;
        for (int i = 0; i < WS_SLOTS; i++)
        {
            if (!l->s[i].used)
            {
                v = i;
                break;
            }
            uint32_t age = now - l->s[i].last_ms;
            if (i == 0 || age > best)
            {
                best = age;
                v = i;
            }
        }
        s = &l->s[v];
        memset(s, 0, sizeof(*s));
        memcpy(s->ip, ip, 16);
        s->used = true;
    }
    if (s->fails < 200)
        s->fails++;
    s->last_ms = now;
    uint32_t b = ws_block_s(s->fails);
    if (b)
        s->until_ms = now + b * 1000u;
    // all addresses together
    if (l->gcount == 0 || now - l->gstart_ms > WS_GLOBAL_WIN_S * 1000u)
    {
        l->gcount = 0;
        l->gstart_ms = now;
    }
    if (++l->gcount >= WS_GLOBAL_MAX)
    {
        l->gblock = true;
        l->guntil_ms = now + WS_GLOBAL_BLOCK_S * 1000u;
        l->gcount = 0;
    }
}

static inline void ws_ok(ws_lim_t *l, const uint8_t ip[16])
{
    ws_slot_t *s = ws_find(l, ip);
    if (s)
        memset(s, 0, sizeof(*s));
}

// Origin header value vs Host header value. No Origin (scripts, curl, HA, same-origin GET) = allowed.
static inline bool ws_same_origin(const char *origin, const char *host)
{
    if (!origin || !origin[0])
        return true;
    if (!host || !host[0])
        return false;
    const char *o = strstr(origin, "://");
    if (!o)
        return false; // "null" and other opaque origins
    o += 3;
    size_t n = strcspn(o, "/");
    return n == strlen(host) && strncasecmp(o, host, n) == 0;
}

#endif
