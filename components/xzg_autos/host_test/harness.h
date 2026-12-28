// harness.h - shared fake port + fake clock + tiny assert framework for the xzg_autos host tests (A2).
// Tests use only the frozen API (xzg_autos.h, autos_port.h), SCHEMA.md and schema/example.json.
#pragma once
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "xzg_autos.h"

/* ------------------------------------------------------------ asserts */
static int g_fail, g_pass;
static const char *g_test = "";
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; \
    fprintf(stderr, "  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, g_test, #c); } } while (0)
#define CHECK_EQ_INT(a, b) do { long _a = (long)(a), _b = (long)(b); if (_a == _b) g_pass++; else { g_fail++; \
    fprintf(stderr, "  FAIL %s:%d [%s] %s == %s (%ld vs %ld)\n", __FILE__, __LINE__, g_test, #a, #b, _a, _b); } } while (0)
#define CHECK_STR(a, b) do { const char *_a = (a), *_b = (b); if (_a && _b && !strcmp(_a, _b)) g_pass++; else { g_fail++; \
    fprintf(stderr, "  FAIL %s:%d [%s] %s == \"%s\" (got \"%s\")\n", __FILE__, __LINE__, g_test, #a, _b ? _b : "(null)", _a ? _a : "(null)"); } } while (0)
#define TEST(name) static void name(void)
#define RUN(name) do { int _f = g_fail; g_test = #name; reset_port(); name(); \
    printf("%s %s\n", g_fail == _f ? "ok  " : "FAIL", #name); } while (0)
static int finish(const char *suite)
{
    printf("%s: %d passed, %d failed\n", suite, g_pass, g_fail);
    return g_fail ? 1 : 0;
}

/* ------------------------------------------------------------ fake clock */
static uint32_t g_now = 1000;     // monotonic ms
static time_t g_epoch = 0;        // wall clock; 0 = not set
static uint32_t f_now_ms(void) { return g_now; }
static bool f_wall(struct tm *lt, uint32_t *epoch)
{
    if (!g_epoch) return false;
    if (lt) localtime_r(&g_epoch, lt);
    if (epoch) *epoch = (uint32_t)g_epoch;
    return true;
}
static void set_tz(const char *tz) { setenv("TZ", tz, 1); tzset(); }
// local wall time in the current TZ
static time_t mk_local(int y, int mo, int d, int h, int mi)
{
    struct tm t = {0};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
    return mktime(&t);
}

/* ------------------------------------------------------------ recorded port calls */
#define REC_MAX 256
typedef struct { char what[12]; uint8_t rule; uint64_t dev; int ep; char a[160]; char b[160]; int qos; bool retain; } rec_t;
static rec_t g_rec[REC_MAX];
static int g_nrec;
static void rec(const char *what, uint8_t rule, uint64_t dev, int ep, const char *a, const char *b)
{
    if (g_nrec >= REC_MAX) return;
    rec_t *r = &g_rec[g_nrec++];
    memset(r, 0, sizeof *r);
    snprintf(r->what, sizeof r->what, "%s", what);
    r->rule = rule; r->dev = dev; r->ep = ep;
    snprintf(r->a, sizeof r->a, "%s", a ? a : "");
    snprintf(r->b, sizeof r->b, "%s", b ? b : "");
}
static int count(const char *what) { int n = 0; for (int i = 0; i < g_nrec; i++) n += !strcmp(g_rec[i].what, what); return n; }
static int count_rule(const char *what, uint8_t rule)
{ int n = 0; for (int i = 0; i < g_nrec; i++) n += !strcmp(g_rec[i].what, what) && g_rec[i].rule == rule; return n; }
// count "state" records of rule with result res
static int count_res(uint8_t rule, const char *res)
{ int n = 0; for (int i = 0; i < g_nrec; i++) n += !strcmp(g_rec[i].what, "state") && g_rec[i].rule == rule && !strcmp(g_rec[i].a, res); return n; }
static const rec_t *nth(const char *what, int k)
{ for (int i = 0; i < g_nrec; i++) if (!strcmp(g_rec[i].what, what) && k-- == 0) return &g_rec[i]; return NULL; }
static bool has_log(uint8_t rule, const char *sub)
{ for (int i = 0; i < g_nrec; i++) if (!strcmp(g_rec[i].what, "log") && (!rule || g_rec[i].rule == rule) && strstr(g_rec[i].a, sub)) return true; return false; }
static void clear_rec(void) { g_nrec = 0; }

/* ------------------------------------------------------------ fake device values */
typedef struct { uint64_t dev; char key[24]; char val[32]; uint32_t age; } zbv_t;
static zbv_t g_zb[16]; static int g_nzb;
static void zb_put(uint64_t dev, const char *key, const char *val, uint32_t age)
{
    for (int i = 0; i < g_nzb; i++) if (g_zb[i].dev == dev && !strcmp(g_zb[i].key, key)) {
        snprintf(g_zb[i].val, sizeof g_zb[i].val, "%s", val); g_zb[i].age = age; return; }
    if (g_nzb < 16) { zbv_t *z = &g_zb[g_nzb++]; z->dev = dev; snprintf(z->key, sizeof z->key, "%s", key);
        snprintf(z->val, sizeof z->val, "%s", val); z->age = age; }
}
typedef struct { uint64_t mac; uint8_t prop, inst; float v; uint32_t age; } blev_t;
static blev_t g_ble[8]; static int g_nble;
static void ble_put(uint64_t mac, uint8_t prop, uint8_t inst, float v, uint32_t age)
{
    for (int i = 0; i < g_nble; i++) if (g_ble[i].mac == mac && g_ble[i].prop == prop && g_ble[i].inst == inst) {
        g_ble[i].v = v; g_ble[i].age = age; return; }
    if (g_nble < 8) g_ble[g_nble++] = (blev_t){mac, prop, inst, v, age};
}
static bool g_mqtt_up = true;
static const char *g_mqtt_base = "xzg";

// key "" = device-level age (youngest report of any key), used by zb_online for unknown devices
static bool f_zb_get(uint64_t ieee, const char *key, char *out, size_t n, uint32_t *age_s)
{
    if (!key[0]) {
        int best = -1;
        for (int i = 0; i < g_nzb; i++) if (g_zb[i].dev == ieee && (best < 0 || g_zb[i].age < g_zb[best].age)) best = i;
        if (best < 0) return false;
        if (out && n) out[0] = 0;
        if (age_s) *age_s = g_zb[best].age;
        return true;
    }
    for (int i = 0; i < g_nzb; i++) if (g_zb[i].dev == ieee && !strcmp(g_zb[i].key, key)) {
        if (out && n) snprintf(out, n, "%s", g_zb[i].val);
        if (age_s) *age_s = g_zb[i].age;
        return true; }
    return false;
}
static int f_zb_set(uint64_t ieee, uint8_t ep, const char *json) { rec("zb_set", 0, ieee, ep, json, NULL); return 0; }
static uint64_t f_zb_group(uint16_t g) { return 0xFFFF000000000000ull | g; }
static bool f_ble_get(uint64_t mac, uint8_t prop, uint8_t inst, float *val, uint32_t *age_s)
{
    for (int i = 0; i < g_nble; i++) if (g_ble[i].mac == mac && g_ble[i].prop == prop && g_ble[i].inst == inst) {
        if (val) *val = g_ble[i].v; if (age_s) *age_s = g_ble[i].age; return true; }
    return false;
}
static int f_ble_cmd(const char *name, const char *json, int len)
{ char b[160]; snprintf(b, sizeof b, "%.*s", len > 0 ? len : 0, json ? json : ""); rec("ble_cmd", 0, 0, 0, name, b); return 0; }
static int f_ir_cmd(const char *name, const char *json, int len)
{ char b[160]; snprintf(b, sizeof b, "%.*s", len > 0 ? len : 0, json ? json : ""); rec("ir_cmd", 0, 0, 0, name, b); return 0; }
static int f_mqtt_pub(const char *topic, const char *payload, int qos, bool retain)
{ rec("mqtt_pub", 0, 0, 0, topic, payload); g_rec[g_nrec - 1].qos = qos; g_rec[g_nrec - 1].retain = retain; return 0; }
static bool f_mqtt_up(void) { return g_mqtt_up; }
static const char *f_mqtt_base(void) { return g_mqtt_base; }
static int f_radio_reset(int uart) { rec("radio_reset", 0, 0, uart, NULL, NULL); return 0; }
static int f_restart(void) { rec("restart", 0, 0, 0, NULL, NULL); return 0; }
static void f_log(uint8_t rule, const char *line) { rec("log", rule, 0, 0, line, NULL); }
static void f_state(uint8_t rule, const char *res) { rec("state", rule, 0, 0, res, NULL); }
static void f_save_enabled(uint8_t rule, bool on) { rec("save_en", rule, 0, on, NULL, NULL); }
static int g_running_max;   // number of running() markers seen
static uint8_t g_running;
static void f_running(uint8_t rule) { g_running = rule; if (rule) g_running_max++; }

static autos_port_t g_port;
static void reset_port(void)
{
    memset(&g_port, 0, sizeof g_port);
    g_port.now_ms = f_now_ms; g_port.wall = f_wall; g_port.zb_get = f_zb_get; g_port.zb_set = f_zb_set;
    g_port.zb_group = f_zb_group; g_port.ble_get = f_ble_get; g_port.ble_cmd = f_ble_cmd; g_port.ir_cmd = f_ir_cmd;
    g_port.mqtt_pub = f_mqtt_pub; g_port.mqtt_up = f_mqtt_up; g_port.mqtt_base = f_mqtt_base;
    g_port.radio_reset = f_radio_reset; g_port.restart = f_restart; g_port.log = f_log; g_port.state = f_state;
    g_port.save_enabled = f_save_enabled; g_port.running = f_running;
    g_port.lat = 0; g_port.lon = 0;
    g_now += 3600000;   // fresh rate-limit windows for every test
    g_epoch = 0; g_nzb = 0; g_nble = 0; g_mqtt_up = true; g_mqtt_base = "xzg"; g_running = 0; g_running_max = 0;
    clear_rec();
    autos_engine_init(&g_port);
    autos_engine_swap(NULL);
}

/* ------------------------------------------------------------ helpers */
static const au_limits_t L_SMALL = AU_LIMITS_SMALL;
static const au_limits_t L_BIG = AU_LIMITS_BIG;

static au_set_t *compile_s(const char *json, uint32_t mask, au_err_t *e)
{
    au_err_t tmp; if (!e) e = &tmp;
    memset(e, 0, sizeof *e);
    return autos_compile(json, strlen(json), &L_SMALL, mask, e);
}
// compile + swap; returns false (and prints the error) when compile fails
static bool load(const char *json)
{
    au_err_t e;
    au_set_t *s = compile_s(json, AU_BLK_ALL, &e);
    if (!s) { fprintf(stderr, "  [%s] compile failed: %s path=%s msg=%s\n", g_test, autos_err_name(e.code), e.path, e.msg);
        g_fail++; return false; }
    autos_engine_swap(s);
    clear_rec();
    return true;
}
#define LOAD(js) do { if (!load(js)) return; } while (0)

// advance both clocks by ms, ticking every step_ms (default 1 s)
static void advance_step(uint32_t ms, uint32_t step)
{
    while (ms) {
        uint32_t d = ms < step ? ms : step;
        g_now += d;
        if (g_epoch) g_epoch += 0;   // wall advanced separately in whole seconds below
        static uint32_t frac; frac += d;
        if (g_epoch && frac >= 1000) { g_epoch += frac / 1000; frac %= 1000; }
        autos_engine_tick(g_now);
        ms -= d;
    }
}
static void advance(uint32_t ms) { advance_step(ms, 1000); }

static void mkev(au_event_t *e, uint8_t src, uint8_t kind)
{
    memset(e, 0, sizeof *e);
    e->src = src; e->kind = kind; e->t = g_now;
}
static void ev_zb(uint64_t dev, const char *key, const char *val, const char *old, uint8_t flags)
{
    au_event_t e; mkev(&e, AU_SRC_ZB, AU_K_VALUE);
    e.dev = dev; e.flags = flags;
    snprintf(e.key, sizeof e.key, "%s", key); snprintf(e.val, sizeof e.val, "%s", val);
    snprintf(e.old, sizeof e.old, "%s", old ? old : "");
    e.key_h = autos_hash(e.key);
    autos_engine_event(&e);
}
static void ev_zb_action(uint64_t dev, const char *val)
{
    au_event_t e; mkev(&e, AU_SRC_ZB, AU_K_ACTION);
    e.dev = dev; strcpy(e.key, "action"); snprintf(e.val, sizeof e.val, "%s", val);
    e.key_h = autos_hash(e.key);
    autos_engine_event(&e);
}
static void ev_ble(uint64_t mac, uint8_t prop, uint8_t inst, const char *val, const char *old)
{
    au_event_t e; mkev(&e, AU_SRC_BLE, AU_K_VALUE);
    e.dev = mac; e.prop = prop; e.inst = inst;
    snprintf(e.val, sizeof e.val, "%s", val); snprintf(e.old, sizeof e.old, "%s", old ? old : "");
    autos_engine_event(&e);
}
static void ev_sys(uint8_t kind, const char *val)
{
    au_event_t e; mkev(&e, AU_SRC_SYS, kind);
    if (val) snprintf(e.val, sizeof e.val, "%s", val);
    autos_engine_event(&e);
}
static void ev_zb_avail(uint64_t dev, uint8_t kind)
{
    au_event_t e; mkev(&e, AU_SRC_ZB, kind); e.dev = dev; autos_engine_event(&e);
}

// Block-level error path: SCHEMA C1 writes "rules[i].do[j]"; the tag field suffix (".t"/".c"/".a") is accepted too.
static bool path_ok(const char *got, const char *want)
{
    if (!strcmp(got, want)) return true;
    size_t n = strlen(want);
    return !strncmp(got, want, n) && want[n ? n - 1 : 0] == ']' &&
           (!strcmp(got + n, ".t") || !strcmp(got + n, ".c") || !strcmp(got + n, ".a"));
}

static char *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)sz + 1);
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); exit(2); }
    b[sz] = 0; fclose(f);
    if (n) *n = (size_t)sz;
    return b;
}
#ifndef EXAMPLE_JSON
#define EXAMPLE_JSON "../schema/example.json"
#endif

#define D1 0x00124b0000000001ull
#define D2 0x00124b0000000002ull
#define D3 0x00124b0000000003ull
#define MAC1 0xa4c138000001ull
