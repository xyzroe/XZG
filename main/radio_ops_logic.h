// Radio tools (NV erase, IEEE address): pure logic (no ESP-IDF), shared by main/radio_ops.c and tools/test/radio_ops_test.c.
// Contract: ~/xzg_development/radio-scan/PLAN2.md section 8 (/api/radioops/*, SSE "radioops").
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { RO_OP_NONE = 0, RO_OP_ERASE, RO_OP_IEEE, RO_OP_BACKUP, RO_OP_RESTORE } ro_op_t;
typedef enum { RO_IDLE = 0, RO_RUNNING, RO_DONE, RO_ERROR } ro_state_t;
typedef enum { RO_M_NV = 1, RO_M_MFG = 2, RO_M_CCFG = 3, RO_M_CLEAR = 4 } ro_method_t; // NV/MFG/CCFG = zb_ieee_method_t

static inline const char *ro_op_name(ro_op_t o)
{
    return o == RO_OP_ERASE ? "erase" : o == RO_OP_IEEE ? "ieee" : o == RO_OP_BACKUP ? "backup" : o == RO_OP_RESTORE ? "restore" : "none";
}
static inline const char *ro_state_name(ro_state_t s)
{
    return s == RO_RUNNING ? "running" : s == RO_DONE ? "done" : s == RO_ERROR ? "error" : "idle";
}

// "00124b0012345678" (display order, MSB first, optional ':' separators) -> LE bytes as on air. false = not 16 hex digits
static inline bool ro_ieee_parse(const char *s, uint8_t le[8])
{
    if (!s) { return false; }
    uint8_t be[8];
    int n = 0;
    for (; *s; s++)
    {
        if (*s == ':') { continue; }
        int v = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (v < 0 || n >= 16) { return false; }
        if (n % 2 == 0) { be[n / 2] = (uint8_t)(v << 4); }
        else { be[n / 2] |= (uint8_t)v; }
        n++;
    }
    if (n != 16) { return false; }
    for (int i = 0; i < 8; i++) { le[i] = be[7 - i]; }
    return true;
}

static inline void ro_ieee_fmt(const uint8_t le[8], char out[17])
{
    for (int i = 0; i < 8; i++) { snprintf(out + i * 2, 3, "%02x", le[7 - i]); }
}

// all-zero and all-FF are "no address" (and refused as a new one)
static inline bool ro_ieee_blank(const uint8_t le[8])
{
    bool z = true, f = true;
    for (int i = 0; i < 8; i++) { z = z && !le[i]; f = f && le[i] == 0xFF; }
    return z || f;
}

// Source of the TI Z-Stack address in use ("factory" "ccfg" "nv" or NULL = not provable). Z-Stack copies the CCFG /
// factory address into NV 0x0001 at first init, so NV alone is no override: fac/ccfg come from a CCFG read (cached),
// own = the override this firmware wrote itself (NULL when none). Blank arguments = unknown.
static inline const char *ro_ti_source(const uint8_t act[8], const uint8_t *fac, const uint8_t *ccfg, const uint8_t *own)
{
    bool b = true;
    for (int i = 0; i < 8; i++) { b = b && (act[i] == 0 || act[i] == 0xFF); }
    if (b) { return NULL; }
    if (ccfg && !ro_ieee_blank(ccfg) && !memcmp(act, ccfg, 8)) { return "ccfg"; }
    if (fac && !ro_ieee_blank(fac) && !memcmp(act, fac, 8)) { return "factory"; }
    if (own && !ro_ieee_blank(own) && !memcmp(act, own, 8)) { return "nv"; }
    if (fac && !ro_ieee_blank(fac)) { return "nv"; } // known factory / CCFG differ: the NV item overrides them
    return NULL;
}

static inline int ro_method_parse(const char *s)
{
    return !s ? 0 : !strcmp(s, "nv") ? RO_M_NV : !strcmp(s, "mfg") ? RO_M_MFG : !strcmp(s, "ccfg") ? RO_M_CCFG : !strcmp(s, "clear") ? RO_M_CLEAR : 0;
}

// POST /ieee body check. Returns NULL (ok) or the error: "bad_param:<field>" / "confirm_required".
// mfg (Silabs write-once) and ccfg (TI CCFG page) also need the address typed again and a second word.
typedef struct { const char *ieee, *method, *confirm, *again, *confirm2; } ro_ieee_body_t;
typedef struct { int method; uint8_t ieee[8]; uint8_t again[8]; } ro_ieee_req_t;
static inline const char *ro_ieee_check(const ro_ieee_body_t *b, ro_ieee_req_t *r)
{
    memset(r, 0, sizeof(*r));
    r->method = ro_method_parse(b->method);
    if (!r->method) { return "bad_param:method"; }
    if (r->method != RO_M_CLEAR && (!ro_ieee_parse(b->ieee, r->ieee) || ro_ieee_blank(r->ieee))) { return "bad_param:ieee"; }
    if (!b->confirm || strcmp(b->confirm, "IEEE")) { return "confirm_required"; }
    if (r->method == RO_M_MFG || r->method == RO_M_CCFG)
    {
        if (!ro_ieee_parse(b->again, r->again) || memcmp(r->again, r->ieee, 8)) { return "confirm_required"; }
        if (!b->confirm2 || strcmp(b->confirm2, r->method == RO_M_MFG ? "PERMANENT" : "CCFG")) { return "confirm_required"; }
    }
    return NULL;
}

// erase level: "full" (default, also when missing) / "quick"; -1 bad
static inline int ro_level_parse(const char *s) { return !s || !strcmp(s, "full") ? 0 : !strcmp(s, "quick") ? 1 : -1; }

typedef struct
{
    int id, uart, progress;
    ro_op_t op;
    ro_state_t state;
    bool restart;       // local mode: the coordinator needs a restart (its network data was dropped)
    char step[24];      // "erasing", "verifying", ...
    char error[24];
} ro_status_t;

static inline size_t ro_status_fmt(char *b, size_t n, const ro_status_t *s)
{
    char err[32] = "null";
    if (s->state == RO_ERROR) { snprintf(err, sizeof(err), "\"%s\"", s->error[0] ? s->error : "error"); }
    int w = snprintf(b, n, "{\"id\":%d,\"uart\":%d,\"op\":\"%s\",\"state\":\"%s\",\"progress\":%d,\"step\":\"%s\",\"error\":%s,\"restart\":%s}",
                     s->id, s->uart, ro_op_name(s->op), ro_state_name(s->state), s->progress, s->step, err, s->restart ? "true" : "false");
    return w > 0 && (size_t)w < n ? (size_t)w : 0;
}

// ---------- backup / restore buffer (RAM only, never on flash; wiped before free) ----------
#define RO_BK_MAX 65536 // PLAN2 section 8: backup file and restore upload max 64 KB

typedef struct { char *d; size_t n, cap; } ro_buf_t;

// append (grows in 4 KB steps up to RO_BK_MAX); -1 when it would not fit or realloc failed
static inline int ro_buf_add(ro_buf_t *b, const char *d, size_t n)
{
    if (n > RO_BK_MAX - b->n) { return -1; }
    if (b->n + n > b->cap)
    {
        size_t c = (b->n + n + 4095) & ~(size_t)4095;
        if (c > RO_BK_MAX) { c = RO_BK_MAX; }
        char *x = (char *)malloc(c);
        if (!x) { return -1; }
        if (b->d) { memcpy(x, b->d, b->n); memset(b->d, 0, b->cap); free(b->d); } // no realloc: the old copy would keep the key
        b->d = x;
        b->cap = c;
    }
    memcpy(b->d + b->n, d, n);
    b->n += n;
    return 0;
}

static inline void ro_buf_free(ro_buf_t *b)
{
    if (b->d) { memset(b->d, 0, b->cap); free(b->d); }
    b->d = NULL;
    b->n = b->cap = 0;
}

// sequential reader over a buffer (zb_backup_read_t shape)
typedef struct { const ro_buf_t *b; size_t pos; } ro_rd_t;
static inline int ro_rd(void *ctx, char *d, size_t max)
{
    ro_rd_t *r = (ro_rd_t *)ctx;
    size_t n = r->b->n - r->pos;
    if (n > max) { n = max; }
    memcpy(d, r->b->d + r->pos, n);
    r->pos += n;
    return (int)n;
}

// restore upload: length must be 1..RO_BK_MAX (chunked uploads have content_len 0 in esp_http_server: refused)
static inline bool ro_upload_len_ok(size_t n) { return n > 0 && n <= RO_BK_MAX; }

// download name: xzg-backup-uart1-<ieee or chip>.json (file name only, no secrets)
static inline void ro_bk_name(char *o, size_t n, int uart, const char *ieee)
{
    snprintf(o, n, "xzg-backup-uart%d%s%s.json", uart + 1, ieee && *ieee ? "-" : "", ieee && *ieee ? ieee : "");
}
