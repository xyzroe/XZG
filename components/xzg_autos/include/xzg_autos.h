// xzg_autos.h - automations v1 rule engine: public API (FROZEN CONTRACT, step 0 of feat/autos-v1).
// Owner: A0. Do not change without A0. Implementation: A1 (components/xzg_autos/src/*). Tests: A2.
// Pure C (C99 + cJSON + libc). No FreeRTOS/ESP-IDF includes here or in src/; the glue (main/auto_glue.c)
// supplies the platform through autos_port_t (autos_port.h). Rule format and block list: SCHEMA.md.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "autos_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- events */

typedef enum { AU_SRC_ZB = 1, AU_SRC_BLE, AU_SRC_IR, AU_SRC_RADIO, AU_SRC_MQTT, AU_SRC_TIME, AU_SRC_SYS, AU_SRC_RULE } au_src_t;

typedef enum {
    AU_K_VALUE = 1,   // zb: value changed          dev=ieee ep key val old
    AU_K_ACTION,      // zb: action (every press)   dev=ieee ep key(default "action") val
    AU_K_ONLINE,      // zb availability            dev=ieee
    AU_K_OFFLINE,     //   "
    AU_K_JOINED,      //   "
    AU_K_LEFT,        //   "
    AU_K_NET,         // zb: coordinator network state changed, val = state text (may be "")
    AU_K_IR,          // ir received: key=preset name ("" none), val=code ("0x..." text), old=protocol name
    AU_K_RADIO_INFO,  // radio: ep = uart 1..2
    AU_K_RADIO_FW,    //   "
    AU_K_MQTT_MSG,    // mqtt rx: ep = filter index (au_mqtt_filter_t), key = topic tail (last 23 chars), val = payload head or
                      //          the extracted JSON field literal when the filter has a key
    AU_K_BOOT,        // sys: engine start (60 s after boot)
    AU_K_NET_UP,      // sys: got IP (eth or wifi)
    AU_K_NET_DOWN,    // sys: lost IP on all interfaces
    AU_K_MQTT_UP,     // sys
    AU_K_MQTT_DOWN,   // sys
    AU_K_HEAP,        // sys: periodic sample (10 s), val = free internal heap bytes as decimal text; hysteresis in engine
    AU_K_TICK,        // reserved (time/every/for/wait run from autos_engine_tick, not from events)
    AU_K_RULE_DONE,   // reserved: rule chaining is internal to the engine, never posted by the glue
    AU_K__COUNT
} au_kind_t;

#define AU_F_ORIGIN_AUTO 0x01  // event caused by our own action (loop guard, set by the glue)

// BLE: dev = MAC packed big-endian in the low 48 bits (aa:bb:cc:dd:ee:ff -> 0xaabbccddeeff), prop/inst from ble_change_t,
// val = the scaled number as text (raw / 10^dec, "%g"). Strings in key/val/old are NUL-terminated and truncated.
// val/old are JSON literal text: numbers "21.5", bools "true", strings with quotes "\"ON\"".
typedef struct {
    uint8_t src, kind, ep, flags;
    uint32_t t;        // now_ms at post time
    uint64_t dev;
    uint16_t key_h;    // autos_hash(key), filled by the producer
    uint8_t prop, inst;
    char key[24];
    char val[32];
    char old[16];
} au_event_t;          // 96 B

/* ---------------------------------------------------------------- limits */

typedef struct {
    uint8_t rules, trig, cond, act, els;    // rules per set, per-rule trigger/condition/action/else counts
    uint16_t file, pool, topic, payload;    // max file bytes, string pool bytes, mqtt topic / payload bytes
} au_limits_t;

#define AU_LIMITS_SMALL {16, 4, 4, 8, 4,  8192, 2048,  96, 128}  // 4 MB or no PSRAM
#define AU_LIMITS_BIG   {48, 4, 4, 8, 4, 24576, 6144, 128, 256}  // PSRAM
#define AU_WAIT_MAX_S   86400u
#define AU_EVERY_MIN_S  10u
#define AU_VARS         8      // global variables, name <= 11 chars, value <= 15 chars (JSON literal)
#define AU_NAME_MAX     24     // rule name chars (without NUL)

/* ---------------------------------------------------------------- blocks available in this build */
// blocks_mask for autos_compile: a rule using a block whose bit is clear fails with AU_E_UNSUPPORTED.
// Engine blocks (time, every, boot, net, mqtt_conn, heap, rule, days, var, rule_on, any, not, wait, log) are always on.
#define AU_BLK_ZB     (1u << 0)   // zb, zb_action, zb_avail, zb_net, zb_online         (coordinator present)
#define AU_BLK_BLE    (1u << 1)   // ble trigger/condition/action
#define AU_BLK_IR     (1u << 2)   // ir trigger/action
#define AU_BLK_RADIO  (1u << 3)   // radio trigger, radio_reset action
#define AU_BLK_MQTT   (1u << 4)   // mqtt trigger/action, mqtt_conn trigger, mqtt_up condition
#define AU_BLK_SYS    (1u << 5)   // restart action
#define AU_BLK_ALL    0x3Fu

/* ---------------------------------------------------------------- errors */

typedef enum {
    AU_OK = 0, AU_E_JSON, AU_E_VERSION, AU_E_LIMIT, AU_E_FIELD, AU_E_TYPE, AU_E_DUP_ID,
    AU_E_UNKNOWN_BLOCK, AU_E_UNSUPPORTED, AU_E_PERSIST, AU_E_NOMEM
} au_code_t;

typedef struct {
    int code;          // au_code_t
    char path[40];     // e.g. "rules[2].when[0].dev" ("" for whole-file errors)
    char msg[48];      // short English text
} au_err_t;

// "json","version","limit","field","type","dup_id","unknown_block","unsupported","persist","nomem"; "ok" for AU_OK
const char *autos_err_name(int code);

/* ---------------------------------------------------------------- compile (any task; pure) */

typedef struct au_set au_set_t;   // compiled rule set (opaque, one heap block)

// Parses and validates a whole rules file ({"v":1,"rules":[...]}). Returns NULL and fills *err on error.
// n = length without NUL (json need not be NUL-terminated). n == 0 or "{}"-like empty -> valid empty set.
au_set_t *autos_compile(const char *json, size_t n, const au_limits_t *l, uint32_t blocks_mask, au_err_t *err);
void autos_free(au_set_t *s);
int autos_rule_count(const au_set_t *s);

// Producer filters. The glue copies these at swap time into its own tables; producers never touch an au_set_t.
uint32_t autos_subs(const au_set_t *s);                     // bit (1u << kind) set when any rule/condition needs that kind
int autos_devs(const au_set_t *s, uint64_t *out, int max);  // sorted unique zb/ble devices referenced; returns count
                                                            // (> max means "too many": glue then disables the filter)
typedef struct { const char *topic; const char *key; } au_mqtt_filter_t;  // key NULL = whole payload; pointers into s
int autos_mqtt_filters(const au_set_t *s, au_mqtt_filter_t *out, int max); // index = AU_K_MQTT_MSG ep

/* ---------------------------------------------------------------- helpers (pure, any task) */

uint16_t autos_hash(const char *key);                       // FNV-1a 32 folded to 16 bit
bool autos_topic_match(const char *filter, const char *topic); // MQTT '+' / '#' rules
// Copies the JSON literal of top-level field `key` from json[0..n) into out (truncated, NUL-terminated); false if absent.
bool autos_json_field(const char *json, size_t n, const char *key, char *out, size_t outn);

/* ---------------------------------------------------------------- engine (auto task ONLY) */

void autos_engine_init(const autos_port_t *p);             // p must outlive the engine
void autos_engine_swap(au_set_t *s);                        // takes ownership, frees the old set, resets run state
                                                            // (keeps runs/last of ids present in both sets)
void autos_engine_event(const au_event_t *e);
uint32_t autos_engine_tick(uint32_t now_ms);                // call at least once per second; returns ms to next deadline
                                                            // (<= 1000)
bool autos_engine_run(uint8_t id);                          // run actions now, conditions skipped; false = no such rule
bool autos_engine_enable(uint8_t id, bool on);              // runtime switch; calls port->save_enabled; false = no rule
uint32_t autos_engine_drops(void);                          // actions dropped by the global cap
// JSON array body for GET /api/auto "rules": [{"id":1,"name":"..","on":true,"runs":12,"last":1735412345,"res":"ok"}]
// res: "" never ran, "ok", "cond", "rate", "err:<code>". Returns length written (truncates at a whole element).
size_t autos_engine_status_json(char *out, size_t n);

#ifdef __cplusplus
}
#endif
