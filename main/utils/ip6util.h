// Pure IPv4/IPv6 address helpers (no ESP-IDF state): parsing, CIDR rules, classification, "[v6]:port" formatting.
// Host-tested by tools/test/net6_test.c. Every address is kept as 16 bytes; IPv4 is the IPv4-mapped form ::ffff:a.b.c.d
// so one 128-bit rule type covers both families (an IPv4 "/n" rule becomes "/96+n").
#ifndef IP6UTIL_H
#define IP6UTIL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "lwip/sockets.h"
#include "lwip/inet.h"
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

typedef struct
{
    uint8_t a[16];
} ipu_addr_t;

typedef struct
{
    ipu_addr_t net; // already masked
    uint8_t bits;   // 0..128
} ipu_rule_t;

static const uint8_t IPU_V4MAP[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};

static inline bool ipu_is_v4(const ipu_addr_t *x) { return memcmp(x->a, IPU_V4MAP, 12) == 0; }

static inline void ipu_from_v4(ipu_addr_t *x, uint32_t be)
{
    memcpy(x->a, IPU_V4MAP, 12);
    memcpy(x->a + 12, &be, 4);
}

static inline uint32_t ipu_v4_be(const ipu_addr_t *x)
{
    uint32_t be = 0;
    if (ipu_is_v4(x))
        memcpy(&be, x->a + 12, 4);
    return be;
}

// From a peer sockaddr (AF_INET or AF_INET6, mapped v4 is normalised). false for other families.
static inline bool ipu_from_sockaddr(ipu_addr_t *x, const struct sockaddr *sa)
{
    if (sa->sa_family == AF_INET)
    {
        ipu_from_v4(x, ((const struct sockaddr_in *)sa)->sin_addr.s_addr);
        return true;
    }
    if (sa->sa_family == AF_INET6)
    {
        memcpy(x->a, &((const struct sockaddr_in6 *)sa)->sin6_addr, 16);
        return true;
    }
    memset(x, 0, sizeof(*x));
    return false;
}

// "a.b.c.d" or an IPv6 literal (optional "%zone" and surrounding [] are ignored)
static inline bool ipu_parse(const char *s, ipu_addr_t *x)
{
    char b[48];
    size_t n = strlen(s);
    if (n && s[0] == '[' && s[n - 1] == ']')
    {
        s++;
        n -= 2;
    }
    if (n == 0 || n >= sizeof(b))
        return false;
    memcpy(b, s, n);
    b[n] = 0;
    char *pc = strchr(b, '%');
    if (pc)
        *pc = 0;
    struct in_addr a4;
    if (strchr(b, ':') == NULL)
    {
        if (inet_pton(AF_INET, b, &a4) != 1)
            return false;
        ipu_from_v4(x, a4.s_addr);
        return true;
    }
    return inet_pton(AF_INET6, b, x->a) == 1;
}

static inline void ipu_mask(ipu_addr_t *x, int bits)
{
    for (int i = 0; i < 16; i++)
    {
        int keep = bits - i * 8;
        x->a[i] &= keep >= 8 ? 0xFF : keep <= 0 ? 0 : (uint8_t)(0xFF << (8 - keep));
    }
}

// "addr[/len]"; IPv4 len 0..32 (stored +96), IPv6 len 0..128. Without "/" a single host.
static inline bool ipu_parse_rule(const char *t, ipu_rule_t *r)
{
    char b[56];
    if (strlen(t) >= sizeof(b))
        return false;
    strcpy(b, t);
    int bits = -1;
    char *sl = strchr(b, '/');
    if (sl)
    {
        *sl = 0;
        char *e = NULL;
        long v = strtol(sl + 1, &e, 10);
        if (!sl[1] || *e || v < 0 || v > 128)
            return false;
        bits = (int)v;
    }
    if (!ipu_parse(b, &r->net))
        return false;
    if (ipu_is_v4(&r->net) && strchr(b, ':') == NULL)
    {
        if (bits > 32)
            return false;
        bits = bits < 0 ? 128 : 96 + bits;
    }
    else if (bits < 0)
        bits = 128;
    r->bits = (uint8_t)bits;
    ipu_mask(&r->net, bits);
    return true;
}

static inline bool ipu_rule_hit(const ipu_rule_t *r, const ipu_addr_t *x)
{
    ipu_addr_t m = *x;
    ipu_mask(&m, r->bits);
    return memcmp(m.a, r->net.a, 16) == 0;
}

static inline bool ipu_same_prefix(const ipu_addr_t *x, const ipu_addr_t *y, int bits)
{
    ipu_addr_t a = *x, b = *y;
    ipu_mask(&a, bits);
    ipu_mask(&b, bits);
    return memcmp(a.a, b.a, 16) == 0;
}

// Classification of native IPv6 (mapped IPv4 returns false everywhere)
static inline bool ipu_is_linklocal(const ipu_addr_t *x) { return x->a[0] == 0xFE && (x->a[1] & 0xC0) == 0x80; }
static inline bool ipu_is_ula(const ipu_addr_t *x) { return (x->a[0] & 0xFE) == 0xFC; }
static inline bool ipu_is_loopback(const ipu_addr_t *x)
{
    static const uint8_t lo[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    return memcmp(x->a, lo, 16) == 0;
}
static inline bool ipu_is_multicast(const ipu_addr_t *x) { return x->a[0] == 0xFF; }
// Global unicast in the IANA sense we care about: not v4, not link-local, not ULA, not multicast/loopback/unspecified
static inline bool ipu_is_global6(const ipu_addr_t *x)
{
    static const uint8_t z[16] = {0};
    return !ipu_is_v4(x) && !ipu_is_linklocal(x) && !ipu_is_ula(x) && !ipu_is_multicast(x) && !ipu_is_loopback(x) &&
           memcmp(x->a, z, 16) != 0;
}

// Text form: dotted quad for mapped v4, RFC 5952-ish compressed for v6 (inet_ntop). out >= 46 bytes.
static inline const char *ipu_ntop(const ipu_addr_t *x, char *out, size_t n)
{
    if (ipu_is_v4(x))
    {
        snprintf(out, n, "%u.%u.%u.%u", x->a[12], x->a[13], x->a[14], x->a[15]);
        return out;
    }
    if (!inet_ntop(AF_INET6, x->a, out, n))
        snprintf(out, n, "?");
    return out;
}

// "host:port" where an IPv6 literal gets brackets ("[2001:db8::1]:80"); host names and IPv4 are unchanged.
// A host already in brackets is kept as is.
static inline int ipu_hostport(char *out, size_t n, const char *host, unsigned port)
{
    bool v6 = host[0] != '[' && strchr(host, ':') != NULL;
    if (port)
        return snprintf(out, n, v6 ? "[%s]:%u" : "%s:%u", host, port);
    return snprintf(out, n, v6 ? "[%s]" : "%s", host);
}

// Splits "host", "host:port", "[v6]:port", "[v6]" or a bare IPv6 literal (no port possible then).
// Returns false when host does not fit. *port untouched when the text has none.
static inline bool ipu_split_hostport(const char *s, char *host, size_t hn, unsigned *port)
{
    const char *h = s, *pe = NULL;
    size_t hl;
    if (s[0] == '[')
    {
        const char *rb = strchr(s, ']');
        if (!rb)
            return false;
        h = s + 1;
        hl = (size_t)(rb - h);
        if (rb[1] == ':')
            pe = rb + 2;
        else if (rb[1])
            return false;
    }
    else
    {
        const char *c = strchr(s, ':');
        if (c && strchr(c + 1, ':')) // two or more colons: bare IPv6 literal
            hl = strlen(s);
        else if (c)
        {
            hl = (size_t)(c - s);
            pe = c + 1;
        }
        else
            hl = strlen(s);
    }
    if (hl == 0 || hl >= hn)
        return false;
    memcpy(host, h, hl);
    host[hl] = 0;
    if (pe)
    {
        char *e = NULL;
        long p = strtol(pe, &e, 10);
        if (!*pe || *e || p <= 0 || p > 65535)
            return false;
        *port = (unsigned)p;
    }
    return true;
}

// "addr/len" (len optional = 64) for a static IPv6 interface address. Rejects v4, multicast, link-local and unspecified.
static inline bool ipu_parse_ifaddr6(const char *s, ipu_addr_t *x, int *bits)
{
    ipu_rule_t r;
    char b[56];
    if (strlen(s) >= sizeof(b))
        return false;
    strcpy(b, s);
    char *sl = strchr(b, '/');
    int len = 64;
    if (sl)
    {
        char *e = NULL;
        long v = strtol(sl + 1, &e, 10);
        if (!sl[1] || *e || v < 1 || v > 128)
            return false;
        len = (int)v;
        *sl = 0;
    }
    if (strchr(b, ':') == NULL || !ipu_parse_rule(b, &r) || ipu_is_v4(&r.net) || ipu_is_multicast(&r.net) ||
        ipu_is_linklocal(&r.net))
        return false;
    static const uint8_t z[16] = {0};
    if (memcmp(r.net.a, z, 16) == 0)
        return false;
    *x = r.net;
    *bits = len;
    return true;
}

#endif
