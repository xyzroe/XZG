#ifndef BOOTGATE_LOGIC_H
#define BOOTGATE_LOGIC_H
// Pure decision of the boot gate (main/bootgate.c, issue #327); host test tools/test/bootgate_test.c
#include <stdbool.h>
#include <stdint.h>

#define BOOTGATE_NONET_S 45  // no network by then: start the services, nothing to download
#define BOOTGATE_SOFT_S 90   // TLS work still pending but none running (e.g. no SNTP): start
#define BOOTGATE_HARD_S 150  // always start by then, even while a download runs

typedef enum
{
    BG_WAIT = 0,
    BG_NOTHING,  // no memory-hungry service to defer
    BG_TLS_DONE, // the boot TLS work is over (ok or failed)
    BG_NO_NET,
    BG_SOFT,
    BG_HARD,
} bootgate_why_t;

static inline const char *bootgate_why_str(bootgate_why_t w)
{
    static const char *const s[] = {"wait", "nothing deferred", "tls done", "no network", "soft deadline", "hard deadline"};
    return (unsigned)w < sizeof(s) / sizeof(s[0]) ? s[w] : "?";
}

// up_s: uptime; deferred: a service waits for the gate; net_seen: the network came up at least once;
// tls_pending: a boot TLS job has not had its first attempt yet; tls_running: a TLS session is open now
static inline bootgate_why_t bootgate_decide(int64_t up_s, bool deferred, bool net_seen, bool tls_pending, bool tls_running)
{
    if (!deferred)
        return BG_NOTHING;
    if (up_s >= BOOTGATE_HARD_S)
        return BG_HARD;
    if (!net_seen)
        return up_s >= BOOTGATE_NONET_S ? BG_NO_NET : BG_WAIT;
    if (!tls_pending && !tls_running)
        return BG_TLS_DONE;
    if (up_s >= BOOTGATE_SOFT_S && !tls_running)
        return BG_SOFT;
    return BG_WAIT;
}
#endif
