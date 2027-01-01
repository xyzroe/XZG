#ifndef BOOTGATE_LOGIC_H
#define BOOTGATE_LOGIC_H
// Pure decision of the boot gate (main/bootgate.c, issue #327); host test tools/test/bootgate_test.c
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#define BOOTGATE_NONET_S 45  // no network by then: start the services, nothing to download
#define BOOTGATE_SOFT_S 90   // TLS work still pending but none running (e.g. no SNTP): start
#define BOOTGATE_HARD_S 150  // always start by then, even while a download runs

// BLE pause around a TLS session (#327 part 2). A TLS session needs TLS_MIN_FREE / TLS_MIN_BLOCK (fwupdate.c, i18n_dl.c:
// 32 KB free, 18 KB block of MALLOC_CAP_8BIT); with less than that plus a margin for the rest of the firmware, BLE is paused.
// Boards with PSRAM have far more 8-bit heap and never pause.
#define BOOTGATE_TLS_FREE (32 * 1024 + 8 * 1024)
#define BOOTGATE_TLS_BLOCK (18 * 1024 + 4 * 1024)
#define BOOTGATE_BLE_PAUSE_MAX_MS 300000u // BLE starts again by itself by then, whatever happens to the session

// always_no_psram: sessions that peak far above TLS_MIN (language download, ~100 KB JSON parsed in RAM; hardware run
// 2026-12-30: 48 KB free / 43 KB block before, 10 KB min free during) pause on every board without PSRAM.
static inline bool bootgate_ble_pause_wanted(bool ble_runs, bool has_psram, bool always_no_psram, uint32_t free_8bit,
                                             uint32_t block_8bit)
{
    if (!ble_runs || has_psram)
        return false;
    return always_no_psram || free_8bit < BOOTGATE_TLS_FREE || block_8bit < BOOTGATE_TLS_BLOCK;
}

// Sessions that pause BLE on a no-PSRAM board whatever the heap looks like at begin: the language download, and the
// parts job (loader/certs, issue #373): its pass 1 fragments the heap, and a pass 2 that fails for TLS memory leaves the
// loader erased, so the repair must never depend on the heap left beside BLE.
static inline bool bootgate_ble_pause_always(const char *what)
{
    return what && (strcmp(what, "lang") == 0 || strcmp(what, "parts") == 0);
}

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
