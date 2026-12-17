// Pure (host-testable) part of the app <-> loader handoff, NVS namespace "ldr", protocol v1 (plan §6).
// Test: cc -I main -o /tmp/ldr_logic_test tools/test/ldr_logic_test.c && /tmp/ldr_logic_test
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LDR_NS "ldr"
#define LDR_PROTO 1
#define LDR_URL_MAX 256
#define LDR_MSG_MAX 96

enum { LDR_OP_NONE = 0, LDR_OP_APP_URL = 1, LDR_OP_APP_UPLOAD = 2, LDR_OP_FS_URL = 3, LDR_OP_FS_UPLOAD = 4, LDR_OP_CERTS_URL = 5 };
enum { LDR_ST_PENDING = 0, LDR_ST_RUNNING = 1, LDR_ST_OK = 2, LDR_ST_FAILED = 3, LDR_ST_NONE = 0xFF };

typedef struct {
    uint8_t op;
    char url[LDR_URL_MAX + 1];
    uint32_t size;    // 0 = unknown
    uint8_t sha[32];
    bool has_sha;
    uint32_t seq;     // optional v1 key (app counter to match a result to its command)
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

static inline bool ldr_op_is_url(uint8_t op) { return op == LDR_OP_APP_URL || op == LDR_OP_FS_URL || op == LDR_OP_CERTS_URL; }

// Validates a command before it is written. Returns NULL when OK, else a short reason.
static inline const char *ldr_cmd_check(const ldr_cmd_t *c)
{
    if (!c || c->op < LDR_OP_APP_URL || c->op > LDR_OP_CERTS_URL) return "bad op";
    size_t n = strnlen(c->url, sizeof c->url);
    if (ldr_op_is_url(c->op)) {
        if (n == 0 || n > LDR_URL_MAX) return "bad url";
        if (strncmp(c->url, "http://", 7) && strncmp(c->url, "https://", 8)) return "bad url scheme";
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)c->url[i] <= ' ' || c->url[i] == '"' || c->url[i] == '\\' || c->url[i] == 0x7f) return "bad url char";
    } else if (n) return "url not allowed";
    return NULL;
}

// A loader speaking an older protocol than the command would refuse it.
static inline bool ldr_proto_ok(uint8_t cmd_ver, uint8_t loader_proto) { return cmd_ver >= 1 && cmd_ver <= loader_proto; }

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
