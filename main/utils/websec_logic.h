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
#define WS_TRUST 4               // addresses that proved the password (RAM only)
#define WS_TRUST_TTL_S 86400u    // trust lasts 24 h after the last success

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
    uint8_t ip[16]; // FULL address (never a /64 key)
    uint8_t fails;
    bool used;
    uint32_t last_ms;
} ws_trust_t;

typedef struct
{
    ws_slot_t s[WS_SLOTS];
    ws_trust_t t[WS_TRUST];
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

// Bucket key of an address: IPv4 (v4-mapped), link-local, loopback/unspecified stay full; other IPv6 (global, ULA) -> /64.
static inline void ws_key(const uint8_t ip[16], uint8_t key[16])
{
    static const uint8_t v4[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    memcpy(key, ip, 16);
    if (memcmp(ip, v4, 12) == 0)
        return;
    if (ip[0] == 0xfe && (ip[1] & 0xc0) == 0x80)
        return; // link-local: all hosts share fe80::/64
    static const uint8_t z[16] = {0};
    if (memcmp(ip, z, 15) == 0 && (ip[15] == 0 || ip[15] == 1))
        return; // unspecified / loopback
    memset(key + 8, 0, 8);
}

static inline ws_trust_t *ws_tfind(ws_lim_t *l, const uint8_t ip[16])
{
    for (int i = 0; i < WS_TRUST; i++)
        if (l->t[i].used && memcmp(l->t[i].ip, ip, 16) == 0)
            return &l->t[i];
    return NULL;
}

// Trusted (proved the password within WS_TRUST_TTL_S, fewer than WS_FREE_TRIES failures since)
static inline ws_trust_t *ws_trusted(ws_lim_t *l, const uint8_t ip[16], uint32_t now)
{
    ws_trust_t *t = ws_tfind(l, ip);
    if (t && (now - t->last_ms) / 1000u < WS_TRUST_TTL_S)
        return t;
    if (t)
        memset(t, 0, sizeof(*t)); // expired: forget it so a 49-day ms wrap cannot revive it
    return NULL;
}

// Seconds the peer must wait (0 = may try). Global block counts for everybody except trusted peers.
static inline uint32_t ws_wait_s(ws_lim_t *l, const uint8_t ip[16], const uint8_t key[16], uint32_t now)
{
    if (ws_trusted(l, ip, now))
        return 0;
    uint32_t w = 0;
    if (l->gblock && ws_future(l->guntil_ms, now))
        w = (l->guntil_ms - now + 999) / 1000;
    ws_slot_t *s = ws_find(l, key);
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

static inline void ws_fail(ws_lim_t *l, const uint8_t ip[16], const uint8_t key[16], uint32_t now)
{
    ws_trust_t *t = ws_trusted(l, ip, now);
    if (t)
    {
        if (++t->fails < WS_FREE_TRIES)
            return; // a trusted peer gets a few guesses, then it is treated like everybody else
        memset(t, 0, sizeof(*t));
    }
    ws_slot_t *s = ws_find(l, key);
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
        memcpy(s->ip, key, 16);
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

static inline void ws_ok(ws_lim_t *l, const uint8_t ip[16], const uint8_t key[16], uint32_t now)
{
    // Reset the bucket only when it belongs to this address alone: a shared /64 bucket must not be
    // cleared by one trusted host (HA succeeding every few seconds would give its /64 neighbours endless tries).
    ws_slot_t *s = memcmp(ip, key, 16) == 0 ? ws_find(l, key) : NULL;
    if (s)
        memset(s, 0, sizeof(*s));
    ws_trust_t *t = ws_tfind(l, ip);
    if (!t)
    {
        int v = 0; // free entry, else the oldest
        uint32_t best = 0;
        for (int i = 0; i < WS_TRUST; i++)
        {
            if (!l->t[i].used)
            {
                v = i;
                break;
            }
            uint32_t age = now - l->t[i].last_ms;
            if (i == 0 || age > best)
            {
                best = age;
                v = i;
            }
        }
        t = &l->t[v];
        memset(t, 0, sizeof(*t));
        memcpy(t->ip, ip, 16);
        t->used = true;
    }
    t->fails = 0;
    t->last_ms = now;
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

// Services the IP lists apply to after a settings save. The page disables the service checkboxes while the list is off,
// and a disabled checkbox is sent as "off" (or not at all), so the form then says nothing about them: keep the stored set.
// listEn: the list switch of this save; web/bridge/ble: the checkbox states of the form; bits: ACC_SVC_* values.
static inline unsigned ws_acc_svc(unsigned stored, bool listEn, bool web, bool bridge, bool ble, unsigned bWeb,
                                  unsigned bBridge, unsigned bBle)
{
    if (!listEn)
        return stored;
    return (web ? bWeb : 0) | (bridge ? bBridge : 0) | (ble ? bBle : 0);
}

// Session ids (#443): 32 lower-case hex chars. Constant-time compare so the time of a wrong guess says nothing.
#define WS_SID_LEN 32
// v: the presented value; only its first 32 chars are compared (the cookie value may be followed by "; other=...").
static inline bool ws_sid_eq(const char *v, const char *sid)
{
    if (!v || !sid || !sid[0])
        return false; // empty slot never matches
    unsigned d = 0;
    for (int i = 0; i < WS_SID_LEN; i++)
    {
        if (!v[i])
            return false; // shorter than a session id (length is not secret)
        d |= (unsigned char)v[i] ^ (unsigned char)sid[i];
    }
    return d == 0;
}
// X-XZG-Session header value: exactly 32 hex chars, nothing before or after.
static inline bool ws_sid_hdr_ok(const char *v)
{
    if (!v)
        return false;
    int n = 0;
    for (; v[n]; n++)
        if (n >= WS_SID_LEN || !((v[n] >= '0' && v[n] <= '9') || (v[n] >= 'a' && v[n] <= 'f')))
            return false;
    return n == WS_SID_LEN;
}
// slot index of v in a session table (n slots of WS_SID_LEN+1), or -1
static inline int ws_sid_find(const char *v, const char (*tab)[WS_SID_LEN + 1], int n)
{
    int hit = -1;
    for (int i = 0; i < n; i++) // no early exit: every slot is compared
        if (ws_sid_eq(v, tab[i]))
            hit = i;
    return hit;
}

#endif
