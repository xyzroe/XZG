// Radio channel energy scan: pure logic (no ESP-IDF), shared by main/radio_scan.c and tools/test/radio_scan_test.c.
// Contract: ~/xzg_development/radio-scan/PLAN.md section 4 (/api/radioscan/*, SSE "radioscan").
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RS_MASK_ALL 0x07FFF800u // channels 11..26
#define RS_CH_MIN 11
#define RS_CH_N 16
#define RS_REPEAT_MAX 10

typedef enum { RS_PROTO_NONE = 0, RS_PROTO_ZSTACK, RS_PROTO_EZSP, RS_PROTO_ZBOSS } rs_proto_t;
typedef enum { RS_MODE_OFF = 0, RS_MODE_BRIDGE, RS_MODE_LOCAL } rs_mode_t;
typedef enum { RS_IDLE = 0, RS_RUNNING, RS_DONE, RS_ERROR, RS_ABORTED } rs_state_t;

static inline const char *rs_proto_name(rs_proto_t p)
{
    return p == RS_PROTO_ZSTACK ? "zstack" : p == RS_PROTO_EZSP ? "ezsp" : p == RS_PROTO_ZBOSS ? "zboss" : "raw";
}
static inline const char *rs_mode_name(rs_mode_t m) { return m == RS_MODE_BRIDGE ? "bridge" : m == RS_MODE_LOCAL ? "local" : "off"; }
static inline const char *rs_state_name(rs_state_t s)
{
    static const char *n[] = {"idle", "running", "done", "error", "aborted"};
    return (unsigned)s < 5 ? n[s] : "idle";
}

// Duration range per protocol: EZSP startScan exponent 0..6 (contract cap, 2^6 x 15.36 ms per channel ~ 1 s),
// Z-Stack Mgmt_NWK_Update_req ScanDuration 0..5.
static inline int rs_dur_max(rs_proto_t p) { return p == RS_PROTO_ZSTACK ? 5 : 6; }
static inline int rs_dur_default(rs_proto_t p) { (void)p; return 3; }

static inline bool rs_mask_ok(uint32_t mask) { return mask != 0 && (mask & ~RS_MASK_ALL) == 0; }
static inline int rs_mask_count(uint32_t mask)
{
    int n = 0;
    for (int c = RS_CH_MIN; c < RS_CH_MIN + RS_CH_N; c++) { n += (mask >> c) & 1; }
    return n;
}

// Body values (has_* = field present). NULL = fine, else the name of the bad field (400 bad_param).
typedef struct { bool has_uart, has_mask, has_dur, has_rep; double uart, mask, dur, rep; } rs_body_t;
typedef struct { int uart; uint32_t mask; int dur, rep; } rs_params_t;
static inline bool rs_is_int(double v) { return v == (double)(long long)v; }
static inline const char *rs_validate(const rs_body_t *b, rs_proto_t proto, rs_params_t *o)
{
    o->uart = 0; o->mask = RS_MASK_ALL; o->dur = rs_dur_default(proto); o->rep = 1;
    if (b->has_uart) { if (!rs_is_int(b->uart) || (b->uart != 0 && b->uart != 1)) return "uart"; o->uart = (int)b->uart; }
    if (b->has_mask) { if (!rs_is_int(b->mask) || b->mask < 0 || b->mask > 4294967295.0 || !rs_mask_ok((uint32_t)b->mask)) return "mask"; o->mask = (uint32_t)b->mask; }
    if (b->has_dur) { if (!rs_is_int(b->dur) || b->dur < 0 || b->dur > rs_dur_max(proto)) return "duration"; o->dur = (int)b->dur; }
    if (b->has_rep) { if (!rs_is_int(b->rep) || b->rep < 1 || b->rep > RS_REPEAT_MAX) return "repeat"; o->rep = (int)b->rep; }
    return NULL;
}

// Z-Stack energy 0..255 (relative) -> estimated dBm -100..-20 (rounded)
static inline int rs_rel_to_dbm(uint8_t raw) { return -100 + (raw * 80 + 127) / 255; }

// EZSP pass timeout (XZG-MT): min(300 s, max(15 s, 2^dur x 16 s)) for a full mask, scaled down never below 15 s
static inline int rs_ezsp_timeout_ms(int dur)
{
    long t = (1L << (dur < 0 ? 0 : dur > 14 ? 14 : dur)) * 16000L;
    return (int)(t < 15000 ? 15000 : t > 300000 ? 300000 : t);
}

// Gate decision for caps / start. Inputs are facts about the port right now.
typedef struct
{
    rs_mode_t mode;
    rs_proto_t proto;   // from the port role (RS_PROTO_NONE = raw)
    bool radio;         // a radio was seen (radio_info) or the local stack runs
    bool net_up;        // local: coordinator network up
    bool zboss_scan;    // the component implements a ZBOSS scan
    bool clients, flash, pipe, scanning, flashing;
} rs_gate_in_t;
typedef struct { bool supported, needs_confirm; const char *reason, *busy; } rs_gate_t;
static inline rs_gate_t rs_gate(const rs_gate_in_t *g)
{
    rs_gate_t r = {true, false, NULL, NULL};
    if (g->proto == RS_PROTO_NONE) { r.reason = "raw"; }
    else if (g->mode == RS_MODE_OFF) { r.reason = "off"; }
    else if (!g->radio) { r.reason = "no_radio"; }
    else if (g->proto == RS_PROTO_ZBOSS && !g->zboss_scan) { r.reason = "zboss_unknown"; }
    else if (g->proto == RS_PROTO_ZSTACK && g->mode == RS_MODE_LOCAL && !g->net_up) { r.reason = "zstack_no_network"; } // bridge: network checked at start (job error no_network)
    if (r.reason) { r.supported = false; return r; }
    r.needs_confirm = (g->mode == RS_MODE_LOCAL && g->net_up) // traffic pauses for the scan time
                      || (g->mode == RS_MODE_BRIDGE && g->proto == RS_PROTO_ZSTACK); // a saved network may be resumed
    if (g->scanning) { r.busy = "scan"; }
    else if (g->flashing || g->flash) { r.busy = "flash"; }
    else if (g->mode == RS_MODE_BRIDGE && g->clients) { r.busy = "client"; }
    else if (g->pipe) { r.busy = "pipe"; }
    return r;
}

// Result of the current / last job (RAM only)
typedef struct { int8_t dbm, peak; int16_t raw; bool has; } rs_ch_t;
typedef struct
{
    int id;
    rs_state_t state;
    int uart;
    rs_proto_t proto;
    bool relative;
    int pass, repeat, progress, cur_ch; // cur_ch 0 = unknown
    rs_ch_t ch[RS_CH_N];
    char error[32];
    long long ts;
} rs_result_t;

static inline void rs_reset(rs_result_t *r, int id, int uart, rs_proto_t p, int repeat, int cur_ch, long long ts)
{
    memset(r, 0, sizeof(*r));
    r->id = id; r->state = RS_RUNNING; r->uart = uart; r->proto = p; r->relative = p == RS_PROTO_ZSTACK;
    r->pass = 1; r->repeat = repeat; r->cur_ch = cur_ch; r->ts = ts;
}

// one channel value; raw < 0 = none (EZSP). Returns false for a channel outside 11..26.
static inline bool rs_put(rs_result_t *r, int ch, int dbm, int raw)
{
    if (ch < RS_CH_MIN || ch >= RS_CH_MIN + RS_CH_N) { return false; }
    rs_ch_t *c = &r->ch[ch - RS_CH_MIN];
    if (dbm < -128) dbm = -128;
    if (dbm > 127) dbm = 127;
    c->dbm = (int8_t)dbm;
    c->peak = c->has && c->peak > dbm ? c->peak : (int8_t)dbm;
    c->raw = (int16_t)raw;
    c->has = true;
    return true;
}

static inline int rs_progress(int done, int total) { return total <= 0 ? 0 : done >= total ? 100 : done * 100 / total; }

// JSON: GET /api/radioscan/status. Returns length (0 = too small).
static inline size_t rs_status_fmt(char *o, size_t sz, const rs_result_t *r)
{
    int n = snprintf(o, sz, "{\"id\":%d,\"state\":\"%s\",\"uart\":%d,\"proto\":\"%s\",\"unit\":\"%s\",\"pass\":%d,\"repeat\":%d,"
                     "\"progress\":%d,\"channels\":[", r->id, rs_state_name(r->state), r->uart, rs_proto_name(r->proto),
                     r->relative ? "relative" : "dbm", r->pass, r->repeat, r->progress);
    for (int i = 0; i < RS_CH_N && n > 0 && (size_t)n < sz; i++)
    {
        const rs_ch_t *c = &r->ch[i];
        char d[8] = "null", p[8] = "null", w[8] = "null";
        if (c->has) { snprintf(d, sizeof(d), "%d", c->dbm); snprintf(p, sizeof(p), "%d", c->peak); }
        if (c->has && c->raw >= 0) { snprintf(w, sizeof(w), "%d", c->raw); }
        n += snprintf(o + n, sz - n, "%s{\"ch\":%d,\"dbm\":%s,\"peak\":%s,\"raw\":%s}", i ? "," : "", RS_CH_MIN + i, d, p, w);
    }
    if (n <= 0 || (size_t)n >= sz) { return 0; }
    char cc[8] = "null", er[40] = "null";
    if (r->cur_ch) { snprintf(cc, sizeof(cc), "%d", r->cur_ch); }
    if (r->error[0]) { snprintf(er, sizeof(er), "\"%s\"", r->error); } // error codes are fixed ASCII words
    n += snprintf(o + n, sz - n, "],\"currentChannel\":%s,\"error\":%s,\"ts\":%lld}", cc, er, r->ts);
    return n > 0 && (size_t)n < sz ? (size_t)n : 0;
}
