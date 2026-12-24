// Pure (host-testable) part of the app <-> loader handoff, NVS namespace "ldr", keys and ops in ldr_proto.h.
// Test: cc -I main -o /tmp/ldr_logic_test tools/test/ldr_logic_test.c && /tmp/ldr_logic_test
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "ldr_proto.h"

typedef struct {
    uint8_t op;
    char url[LDR_URL_MAX + 1];
    uint32_t size;    // 0 = unknown
    uint8_t sha[32];
    bool has_sha;
    uint32_t seq;     // optional (app counter to match a result to its command)
    char tok[LDR_TOKEN_LEN + 1];   // "" = the loader page is open. Set it only when somebody gets it: nobody could use the page otherwise
    // op 6 only: the web FS of the same release (keys fsurl/fssize/fssha)
    char fsurl[LDR_URL_MAX + 1];
    uint32_t fssize;
    uint8_t fssha[32];
    bool has_fssha;
} ldr_cmd_t;

typedef struct {
    bool supported;   // factory (loader) partition present
    bool present;     // a command/result was found in NVS
    uint8_t op, state, tries, lproto;
    int32_t err;
    uint32_t seq;
    char msg[LDR_MSG_MAX + 1];
    char lver[33];
} ldr_result_t;

static inline bool ldr_op_is_url(uint8_t op) { return op == LDR_OP_APP_URL || op == LDR_OP_FS_URL || op == LDR_OP_APP_FS_URL; }

static inline const char *ldr_url_check(const char *u, size_t cap)
{
    size_t n = strnlen(u, cap);
    if (n == 0 || n > LDR_URL_MAX) return "bad url";
    if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) return "bad url scheme";
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)u[i] <= ' ' || u[i] == '"' || u[i] == '\\' || u[i] == 0x7f) return "bad url char";
    return NULL;
}

// Validates a command before it is written. Returns NULL when OK, else a short reason.
static inline const char *ldr_cmd_check(const ldr_cmd_t *c)
{
    if (!c || !(c->op == LDR_OP_APP_URL || c->op == LDR_OP_APP_UPLOAD || c->op == LDR_OP_FS_URL || c->op == LDR_OP_FS_UPLOAD ||
                c->op == LDR_OP_APP_FS_URL || c->op == LDR_OP_RECOVER))
        return "bad op";   // certs: the app writes them itself
    size_t t = strnlen(c->tok, sizeof c->tok);
    if (t && (t != LDR_TOKEN_LEN || strspn(c->tok, "0123456789abcdef") != t)) return "bad token";
    const char *w;
    if (ldr_op_is_url(c->op)) {
        if ((w = ldr_url_check(c->url, sizeof c->url))) return w;
    } else if (strnlen(c->url, sizeof c->url)) return "url not allowed";
    if (c->op == LDR_OP_APP_FS_URL) {
        if ((w = ldr_url_check(c->fsurl, sizeof c->fsurl))) return w;
    } else if (strnlen(c->fsurl, sizeof c->fsurl)) return "fs url not allowed";
    return NULL;
}

// A loader speaking an older protocol than the command would refuse it.
static inline bool ldr_proto_ok(uint8_t cmd_ver, uint8_t loader_proto) { return cmd_ver >= 1 && cmd_ver <= loader_proto; }

// ---------- POST /app/boot: a restart into the loader is never an accident ----------

// "host[:port]" without the default port of `scheme_https`
static inline size_t ldr_host_len(const char *h, bool https)
{
    size_t n = strlen(h), d = https ? 4 : 3;
    return n > d && !strcmp(h + n - d, https ? ":443" : ":80") ? n - d : n;
}

// Header values, NULL = header missing. Returns NULL when the request may go on, else the reason (answer 403).
// confirm: a scan or a link does not send it, and a page of another site cannot (CORS: a custom header needs a preflight,
// which this path does not answer). origin: sent by browsers, not by scripts; if there it must be this device.
static inline const char *ldr_boot_req_check(const char *host, const char *origin, const char *confirm)
{
    if (!confirm || strcmp(confirm, LDR_CONFIRM_VAL)) return "confirmation needed: header " LDR_CONFIRM_HDR ": " LDR_CONFIRM_VAL;
    if (!origin) return NULL;
    bool https = !strncasecmp(origin, "https://", 8);
    if (!host || !host[0] || (!https && strncasecmp(origin, "http://", 7))) return "request from another site";
    origin += https ? 8 : 7;
    size_t n = ldr_host_len(origin, https);
    return n && n == ldr_host_len(host, https) && !strncasecmp(origin, host, n) ? NULL : "request from another site";
}

// ---------- Crash loop of a confirmed app (an unconfirmed one is dropped by the bootloader) ----------
#define LDR_CRASH_MAX 5        // crash resets without LDR_CRASH_UP_S of uptime in between -> LDR_OP_RECOVER
#define LDR_CRASH_UP_S 600     // same uptime as for the "last good release" (FWU_GOOD_S): no gap between the two rules

// NVS value LDR_K_CRASH: count in the low byte, the upper 24 bits name the build (another build starts at 0).
// Returns the new value for this start. Only a crash counts; a restart or power-on in between neither counts nor clears,
// so the pattern crash / power cycle / crash gets there too. *give_up = enter the loader; the counter starts again then,
// so a loader that cannot help and starts the app anyway does not get it back at once.
static inline uint32_t ldr_crash_step(uint32_t v, uint32_t build, bool crash_reset, bool *give_up)
{
    uint32_t n = (v ^ build) >> 8 ? 0 : v & 0xff;
    if (crash_reset) n++;
    *give_up = n >= LDR_CRASH_MAX;
    if (*give_up) n = 0;
    return n ? (build & ~0xffu) | n : 0;   // 0 = nothing to remember, the key is erased
}

static inline const char *ldr_phase(const ldr_result_t *r)
{
    if (!r->supported) return "unsupported";
    if (!r->present || r->state == LDR_ST_NONE) return "idle";
    switch (r->state) {
    case LDR_ST_PENDING: return "pending";
    case LDR_ST_RUNNING: return "running";
    case LDR_ST_OK: return "ok";
    case LDR_ST_FAILED: return "failed";
    default: return "unknown";
    }
}

// JSON for GET /api/loader/status. Field names follow the loader /status (err, msg, ver -> loader_ver).
static inline int ldr_status_json(const ldr_result_t *r, char *o, size_t n)
{
    char m[LDR_MSG_MAX + 1], v[sizeof r->lver];
    const char *srcs[2] = {r->msg, r->lver};
    char *dsts[2] = {m, v};
    size_t caps[2] = {sizeof m, sizeof v};
    for (int k = 0; k < 2; k++) {   // JSON-safe copy: drop quotes, backslashes and control chars
        size_t j = 0;
        for (const char *s = srcs[k]; *s && j + 1 < caps[k]; s++)
            if ((unsigned char)*s >= ' ' && *s != '"' && *s != '\\') dsts[k][j++] = *s;
        dsts[k][j] = 0;
    }
    int pct = r->supported && r->present && r->state == LDR_ST_OK ? 100 : 0;
    return snprintf(o, n, "{\"phase\":\"%s\",\"pct\":%d,\"err\":%ld,\"msg\":\"%s\",\"op\":%u,\"tries\":%u,\"seq\":%lu,\"loader_ver\":\"%s\",\"lproto\":%u}",
                    ldr_phase(r), pct, (long)r->err, m, r->op, r->tries, (unsigned long)r->seq, v, r->lproto);
}
