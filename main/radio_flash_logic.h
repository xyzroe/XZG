#pragma once
// Pure helpers of radio_flash.c (host-tested: tools/test/radio_flash_test.c). No ESP-IDF, no allocation.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// file kinds / firmware types as the API spells them (values = zb_fw_kind_t / zb_fw_type_t)
enum { RFL_KIND_UNKNOWN = 0, RFL_KIND_HEX, RFL_KIND_GBL, RFL_KIND_BIN };
enum { RFL_TYPE_UNKNOWN = 0, RFL_TYPE_COORDINATOR, RFL_TYPE_ROUTER, RFL_TYPE_THREAD, RFL_TYPE_MULTIPAN };
// UART roles (values = uart_role_t)
enum { RFL_ROLE_RAW = 0, RFL_ROLE_ZSTACK = 1, RFL_ROLE_EZSP = 2, RFL_ROLE_ZBOSS = 3 };

static inline int rfl_kind_from_name(const char *s)
{
    if (!s) return RFL_KIND_UNKNOWN;
    return !strcmp(s, "hex") ? RFL_KIND_HEX : !strcmp(s, "gbl") ? RFL_KIND_GBL : !strcmp(s, "bin") ? RFL_KIND_BIN : RFL_KIND_UNKNOWN;
}

static inline int rfl_type_from_name(const char *s)
{
    if (!s) return RFL_TYPE_UNKNOWN;
    return !strcmp(s, "coordinator") ? RFL_TYPE_COORDINATOR : !strcmp(s, "router") ? RFL_TYPE_ROUTER
         : !strcmp(s, "thread") ? RFL_TYPE_THREAD : !strcmp(s, "multipan") ? RFL_TYPE_MULTIPAN : RFL_TYPE_UNKNOWN;
}

// Largest accepted file per kind (Content-Length): HEX text 2 MB, GBL 1 MB, BIN 4 MB; unknown kind: the biggest.
static inline uint32_t rfl_size_limit(int kind)
{
    return kind == RFL_KIND_HEX ? 2u << 20 : kind == RFL_KIND_GBL ? 1u << 20 : 4u << 20;
}

// https only, printable ASCII without spaces / quotes, 12..255 chars
static inline bool rfl_url_valid(const char *u)
{
    if (!u || strncmp(u, "https://", 8) != 0) return false;
    size_t n = strlen(u);
    if (n < 12 || n > 255 || u[8] == '/' || u[8] == 0) return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)u[i] <= ' ' || (unsigned char)u[i] >= 0x7f || u[i] == '"' || u[i] == '\\') return false;
    return true;
}

static inline bool rfl_baud_valid(int b) { return b >= 9600 && b <= 2000000; }

// Role after a successful flash: coordinator -> the NCP role of the family, everything else -> raw.
static inline int rfl_after_role(int type, int kind)
{
    if (type != RFL_TYPE_COORDINATOR) return RFL_ROLE_RAW;
    return kind == RFL_KIND_HEX ? RFL_ROLE_ZSTACK : kind == RFL_KIND_GBL ? RFL_ROLE_EZSP : kind == RFL_KIND_BIN ? RFL_ROLE_ZBOSS : RFL_ROLE_RAW;
}
static inline const char *rfl_role_name(int r)
{
    return r == RFL_ROLE_ZSTACK ? "zstack" : r == RFL_ROLE_EZSP ? "ezsp" : r == RFL_ROLE_ZBOSS ? "zboss" : "raw";
}

static inline const char *rfl_type_name(int t)
{
    static const char *const n[] = {"unknown", "coordinator", "router", "thread", "multipan"};
    return t >= 0 && t <= RFL_TYPE_MULTIPAN ? n[t] : "unknown";
}

// Firmware version to remember after a flash: `ver` as given (only [A-Za-z0-9._-], max size-1), else from the file
// name / URL tail: a 20yymmdd date, else the last dotted number (7.4.5 / 2.4.4.0). "" when nothing fits.
static inline void rfl_ver(const char *ver, const char *name, char *out, size_t size)
{
    size_t o = 0;
    if (!size) return;
    out[0] = 0;
    for (const char *p = ver; p && *p && o + 1 < size; p++)
        if ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '.' || *p == '_' || *p == '-') out[o++] = *p;
    out[o] = 0;
    if (o || !name) return;
    const char *b = strrchr(name, '/');
    b = b ? b + 1 : name;
    const char *dot = NULL;
    size_t dn = 0;
    for (const char *p = b; *p; p++) {
        if (*p < '0' || *p > '9' || (p > b && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.'))) continue;
        size_t n = 0;
        while (p[n] >= '0' && p[n] <= '9') n++;
        if (n == 8 && p[0] == '2' && p[1] == '0') { // a date wins
            snprintf(out, size, "%.8s", p);
            return;
        }
        size_t m = n, parts = 1;
        while (p[m] == '.' && p[m + 1] >= '0' && p[m + 1] <= '9') { m++; while (p[m] >= '0' && p[m] <= '9') m++; parts++; }
        if (parts >= 3) { dot = p; dn = m; }
    }
    if (dot) snprintf(out, size, "%.*s", (int)(dn < size ? dn : size - 1), dot);
}

// "1a2b3c4d" (exactly 8 hex digits) -> value; false otherwise or 0 (0 means "no expectation" to the engine)
static inline bool rfl_crc_parse(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    if (!s || strlen(s) != 8) return false;
    for (int i = 0; i < 8; i++)
    {
        char c = s[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v << 4 | (uint32_t)d;
    }
    *out = v;
    return v != 0;
}

static inline int rfl_pct(uint32_t done, uint32_t total)
{
    if (!total) return 0;
    uint64_t p = (uint64_t)done * 100u / total;
    return p > 100 ? 100 : (int)p;
}

// JSON string body (no quotes): escapes " \ and control chars, cuts at size; returns the new position.
static inline size_t rfl_esc(char *o, size_t pos, size_t size, const char *s)
{
    for (; s && *s && pos + 7 < size; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[pos++] = '\\'; o[pos++] = (char)c; }
        else if (c < 0x20) pos += (size_t)snprintf(o + pos, size - pos, "\\u%04x", c);
        else o[pos++] = (char)c;
    }
    if (pos < size) o[pos] = 0;
    return pos;
}

typedef struct
{
    const char *state, *src, *pass, *msg, *chip;
    int uart, pct;
    uint32_t done, total;
    bool has_check;
    const char *kind, *family, *err, *warn;
    uint32_t size, crc32;
    int bl_pin, bl_level;
    bool bl_enabled, sl_signed, sl_encrypted;
    int esp_chip;
    bool has_after;
    const char *after_role;
    int after_baud;
} rfl_status_t;

// The status object of GET /api/radiofw/status and SSE "radio_fw" (PLAN §7). Returns length, 0 = did not fit.
static inline size_t rfl_status_fmt(char *o, size_t size, const rfl_status_t *s)
{
    size_t p = 0;
#define RFL_PUT(...) do { if (p < size) { int _n = snprintf(o + p, size - p, __VA_ARGS__); p = _n < 0 ? size : p + (size_t)_n; } } while (0)
#define RFL_STR(key, v) do { RFL_PUT(",\"%s\":\"", key); if (p < size) p = rfl_esc(o, p, size, v); RFL_PUT("\""); } while (0)
    RFL_PUT("{\"state\":\"%s\",\"uart\":%d", s->state ? s->state : "idle", s->uart);
    RFL_STR("src", s->src ? s->src : "");
    RFL_STR("pass", s->pass ? s->pass : "");
    RFL_PUT(",\"pct\":%d,\"done\":%lu,\"total\":%lu", s->pct, (unsigned long)s->done, (unsigned long)s->total);
    RFL_STR("msg", s->msg ? s->msg : "");
    if (s->has_check)
    {
        RFL_PUT(",\"check\":{\"kind\":\"%s\"", s->kind ? s->kind : "unknown");
        RFL_STR("family", s->family ? s->family : "");
        RFL_PUT(",\"size\":%lu,\"crc32\":\"%08lx\",\"blPin\":%d,\"blLevel\":%d,\"blEnabled\":%s,\"signed\":%s,\"encrypted\":%s,\"espChip\":%d",
                (unsigned long)s->size, (unsigned long)s->crc32, s->bl_pin, s->bl_level, s->bl_enabled ? "true" : "false",
                s->sl_signed ? "true" : "false", s->sl_encrypted ? "true" : "false", s->esp_chip);
        RFL_STR("err", s->err ? s->err : "");
        RFL_STR("warn", s->warn ? s->warn : "");
        RFL_PUT("}");
    }
    RFL_STR("chip", s->chip ? s->chip : "");
    if (s->has_after) RFL_PUT(",\"after\":{\"role\":\"%s\",\"baud\":%d}", s->after_role ? s->after_role : "raw", s->after_baud);
    RFL_PUT("}");
#undef RFL_PUT
#undef RFL_STR
    return p < size ? p : 0;
}
