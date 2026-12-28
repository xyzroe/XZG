// auto_glue.h - automations glue (FROZEN CONTRACT, step 0 of feat/autos-v1). Implementation: A3 (main/auto_glue.c).
// Users: main.c (start), zigbee/ble/ir glue hooks, radio tap, mqtt.c + auto_api.c (A4).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "xzg_autos.h"

#define AUTO_RULES_PATH "/persist/auto/rules.json"   // + ".bak" (previous) and ".tmp" (write in progress)

// Starts the glue: loads autoCfg + crash counters, decides safe mode; the task and queue are created only when the
// engine is on (60 s after this call the BOOT event is posted). Called once from app_main after settings, persist FS
// and network init. No-op when CONFIG_XZG_AUTOS is off.
void auto_glue_start(void);

// Producer entry, any task, never blocks: subscription-mask + device-filter check, copy, xQueueSend(.., 0).
// Fills e->t and e->key_h if zero. Drops (counted) when paused (flash mode / OTA), full, or engine off.
void autos_post(const au_event_t *e);
// Convenience for sys events (AU_SRC_SYS + kind, val = optional text).
void autos_post_sys(uint8_t kind, const char *val);
// MQTT rx tap (mqtt task, A4 calls it for every message before handle_cmd): matches the glue's filter copy,
// skips our own in-flight publishes (loop guard), posts AU_K_MQTT_MSG. Cheap when no mqtt trigger exists.
void auto_glue_mqtt_rx(const char *topic, int tlen, const char *data, int dlen);
// Topics to subscribe (copy of the current filter set): malloc'd "t1\0t2\0...\0", *count entries, NULL when none.
// Called by mqtt.c from its own publish task (mqtt_auto_resubscribe only signals it).
char *auto_glue_mqtt_topics(int *count);

// ---- control (any task except the auto task; synchronous request to the auto task, waits <= 500 ms)
// Rules file
int auto_rules_read(char **buf, size_t *n);        // malloc'd copy of the file, "{\"v\":1,\"rules\":[]}" when absent; 0 ok
int auto_rules_write(const char *json, size_t n);  // tmp -> fsync -> rename, previous -> .bak; 0 ok, <0 = AU_E_PERSIST
void auto_glue_limits(au_limits_t *l);             // from esp_psram_get_size()
uint32_t auto_glue_blocks(void);                   // AU_BLK_* of this build (+ AU_BLK_ZB only with the coordinator)
// Validate only (json, version, limits, blocks of this build). 0 ok, else au_code_t and *err filled.
int auto_glue_check(const char *json, size_t n, au_err_t *err);
// Validate, save (when save) and swap into the engine. 0 ok, else au_code_t and *err filled; file untouched on error.
int auto_glue_apply(const char *json, size_t n, bool save, au_err_t *err);
int auto_glue_run(uint8_t id);                     // 0 ok, -1 no such rule, -2 engine off / safe / paused / timeout
int auto_glue_enable(uint8_t id, bool on);         // persisted; same codes, -3 = file write failed (engine off)
int auto_glue_cfg(bool on, float lat, float lon);  // saves autoCfg; starts/stops the task; 0 ok
void auto_glue_latlon(float *lat, float *lon);     // saved autoCfg lat/lon (0/0 = unknown)
int auto_glue_safe_off(void);                      // leaves safe mode, clears counters, starts the engine if on; 0 ok

// ---- state
typedef struct {
    bool on, safe, running, zb_active;
    uint8_t suspect;          // rule id blamed for crashes, 0 = none
    uint32_t drops;           // queue drops + engine action drops
} auto_state_t;
void auto_glue_state(auto_state_t *st);
// Whole body of GET /api/auto (§9 + "blocks" + "zbActive"), malloc'd, caller frees. NULL on OOM.
char *auto_glue_status_json(void);
// Log ring as text ("<t> r<id> <text>\n" lines), malloc'd, caller frees.
char *auto_glue_log_text(void);
