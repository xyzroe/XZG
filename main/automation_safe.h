// automation_safe.h - pure (host-testable) safety logic of the automations glue (A3): crash counting / safe mode, rate limits
// for radio reset and restart, the loop-guard echo cache. No ESP-IDF / FreeRTOS includes; times are passed in.
// Tests: tools/test/automation_safe_test.c (A2). Used by main/automation_glue.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- crash counter / safe mode (plan §7.3) */

#define AU_CRASH_RULE_MAX   2     // crashes with the same running rule id -> that rule is disabled
#define AU_CRASH_ENGINE_MAX 3     // crash resets without AU_CRASH_UP_S of uptime (any id) -> engine off (safe mode)
#define AU_CRASH_UP_S       600   // uptime that clears the counters (same as LDR_CRASH_UP_S)
#define AU_RTC_MAGIC        0xA7u // upper byte of the RTC_NOINIT marker; low byte = running rule id

// NVS "automationCrash" (u32): byte0 = crash resets (any id), byte1 = suspect rule id, byte2 = crashes of the suspect.
typedef struct { uint8_t n, id, id_n; } au_crash_t;

static inline au_crash_t au_crash_unpack(uint32_t v)
{
    au_crash_t c = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16)};
    return c;
}
static inline uint32_t au_crash_pack(au_crash_t c) { return (uint32_t)c.n | (uint32_t)c.id << 8 | (uint32_t)c.id_n << 16; }

// RTC marker word: magic + id. Returns the rule id stored in a valid marker, 0 otherwise (garbage after power-on).
static inline uint32_t au_rtc_mark(uint8_t id) { return id ? (AU_RTC_MAGIC << 24) | (0x5Au << 16) | id : 0; }
static inline uint8_t au_rtc_id(uint32_t w) { return (w >> 16) == ((AU_RTC_MAGIC << 8) | 0x5Au) && (w & 0xff00u) == 0 ? (uint8_t)w : 0; }

#define AU_SAFE_NONE         0
#define AU_SAFE_DISABLE_RULE 1    // write on:false for *disable_id
#define AU_SAFE_ENGINE_OFF   2    // set automationCfg.safe

// One boot. crash = the reset reason was panic / watchdog; rtc_id = au_rtc_id(marker) (only meaningful on a crash).
// Updates *c and returns AU_SAFE_* flags. A restart or power-on neither counts nor clears (ldr_crash_step semantics).
static inline int au_crash_step(au_crash_t *c, bool crash, uint8_t rtc_id, uint8_t *disable_id)
{
    int r = AU_SAFE_NONE;
    *disable_id = 0;
    if (!crash) return r;
    if (c->n < 255) c->n++;
    if (rtc_id) {
        if (c->id == rtc_id) { if (c->id_n < 255) c->id_n++; }
        else { c->id = rtc_id; c->id_n = 1; }
        if (c->id_n >= AU_CRASH_RULE_MAX) { r |= AU_SAFE_DISABLE_RULE; *disable_id = c->id; c->id_n = 0; }
    }
    if (c->n >= AU_CRASH_ENGINE_MAX) { r |= AU_SAFE_ENGINE_OFF; c->n = 0; }
    return r;
}

// AU_CRASH_UP_S of uptime reached: counters cleared; the suspect id is kept only while the engine is in safe mode
// (the page shows it).
static inline void au_crash_uptime(au_crash_t *c, bool safe)
{
    c->n = 0;
    c->id_n = 0;
    if (!safe) c->id = 0;
}

/* ---------------------------------------------------------------- action limits (plan §7, SCHEMA C4) */

#define AU_RADIO_RESET_MS (10u * 60u * 1000u)   // 1 radio reset per 10 min per uart
#define AU_RESTART_GAP_S  3600u                 // 1 restart per hour
#define AU_RESTART_UP_S   600u                  // never within 10 min of boot

// Generic "at most once per period_ms": *last_ms = 0 means never. Updates *last_ms when allowed.
static inline bool au_limit_ok(uint32_t now_ms, uint32_t *last_ms, uint32_t period_ms)
{
    if (*last_ms && now_ms - *last_ms < period_ms) return false;
    *last_ms = now_ms ? now_ms : 1;
    return true;
}

// Restart allowed? uptime_s since boot; epoch = wall time now (0 = clock not set); *last_epoch = wall time of the last
// rule restart kept across the reboot (RTC), 0 = none. Updates *last_epoch when allowed (only with a valid clock).
static inline bool au_restart_ok(uint32_t uptime_s, uint32_t epoch, uint32_t *last_epoch)
{
    if (uptime_s < AU_RESTART_UP_S) return false;
    if (epoch && *last_epoch && epoch >= *last_epoch && epoch - *last_epoch < AU_RESTART_GAP_S) return false;
    *last_epoch = epoch;
    return true;
}

/* ---------------------------------------------------------------- loop guard echo cache (plan §7.2) */

#define AU_ECHO_N      8
#define AU_ECHO_ZB_MS  2000u   // zb change coming back after our set
#define AU_ECHO_MQ_MS  3000u   // our own mqtt publish coming back (the MQTT task sends enqueued messages up to ~1 s later)

typedef struct { uint64_t dev; uint32_t h; uint32_t t; } au_echo_ent_t;   // t = 0: free
typedef struct { au_echo_ent_t e[AU_ECHO_N]; uint8_t next; } au_echo_t;

// Remember (dev, h) set at now_ms (ring, oldest overwritten).
static inline void au_echo_add(au_echo_t *c, uint64_t dev, uint32_t h, uint32_t now_ms)
{
    for (int i = 0; i < AU_ECHO_N; i++)
        if (c->e[i].t && c->e[i].dev == dev && c->e[i].h == h) { c->e[i].t = now_ms ? now_ms : 1; return; }
    au_echo_ent_t *x = &c->e[c->next];
    c->next = (uint8_t)((c->next + 1) % AU_ECHO_N);
    x->dev = dev; x->h = h; x->t = now_ms ? now_ms : 1;
}

// true when (dev, h) was added less than window_ms ago (the entry stays: several reports may echo one set).
static inline bool au_echo_hit(const au_echo_t *c, uint64_t dev, uint32_t h, uint32_t now_ms, uint32_t window_ms)
{
    for (int i = 0; i < AU_ECHO_N; i++)
        if (c->e[i].t && c->e[i].dev == dev && c->e[i].h == h && now_ms - c->e[i].t < window_ms) return true;
    return false;
}

/* ---------------------------------------------------------------- mqtt payload */

// A whole MQTT payload as an engine value. Numbers, true/false/null and JSON strings, objects and arrays stay as they are;
// plain text is quoted, so `"eq":"ON"` (stored as the JSON literal "ON") matches the payload ON. Text with a quote or a
// backslash, or too long to quote, stays raw (it cannot equal a comparator literal anyway).
static inline void au_raw_val(char *out, size_t cap, const char *d, int n)
{
    if (!cap) return;
    out[0] = 0;
    if (!d || n <= 0) return;
    bool lit = d[0] == '"' || d[0] == '{' || d[0] == '[' || (n == 4 && (!memcmp(d, "true", 4) || !memcmp(d, "null", 4))) ||
               (n == 5 && !memcmp(d, "false", 5));
    if (!lit) {
        char t[32], *e;
        if ((size_t)n < sizeof t) { memcpy(t, d, (size_t)n); t[n] = 0; strtod(t, &e); lit = e != t && !*e; }
    }
    bool plain = !lit && (size_t)n + 2 < cap && !memchr(d, '"', (size_t)n) && !memchr(d, '\\', (size_t)n);
    size_t m = (size_t)n < cap - 1 ? (size_t)n : cap - 1;
    if (plain) { out[0] = '"'; memcpy(out + 1, d, (size_t)n); out[n + 1] = '"'; out[n + 2] = 0; }
    else { memcpy(out, d, m); out[m] = 0; }
}

/* ---------------------------------------------------------------- misc */

// Queue records: 16 on boards without PSRAM, 32 with PSRAM (plan §3).
static inline int au_queue_len(bool psram) { return psram ? 32 : 16; }

// Engine task should run: enabled, not in safe mode, start delay over.
static inline bool au_should_run(bool on, bool safe, uint32_t uptime_ms, uint32_t delay_ms) { return on && !safe && uptime_ms >= delay_ms; }

// Device filter (sorted unique list; n < 0 = filter off -> everything wanted, n == 0 = nothing).
static inline bool au_dev_in(const uint64_t *list, int n, uint64_t dev)
{
    if (n < 0) return true;
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (list[m] == dev) return true;
        if (list[m] < dev) lo = m + 1; else hi = m - 1;
    }
    return false;
}

#ifdef __cplusplus
}
#endif
