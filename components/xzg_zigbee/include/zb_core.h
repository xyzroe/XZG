#pragma once
// Core API for other lines (line A). See docs/ZIGBEE_INTERFACES.md §1/§2/D6.
// Device structs are owned by the zb_core task. Other tasks: zb_core_lock() around read-only access,
// or the zb_api_* copy-out helpers, or post a command (zb_cmd_post).
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"
#include "zb_adapter.h"
#include "zb_types.h"

// ZB_EVT_CMD: evt.status = zb_cmd_t, evt.ieee/nwk/src_ep as noted, evt.data = optional payload (UTF-8, freed by core)
typedef enum {
    ZB_CMD_PERMIT = 1,  // nwk = seconds (0 = stop)
    ZB_CMD_REMOVE,      // ieee, tsn = force
    ZB_CMD_RENAME,      // ieee, data = new name
    ZB_CMD_REINTERVIEW, // ieee
    ZB_CMD_LIB_DONE,    // ieee = 0, nwk = result (1 ok, 2 missing, 3 generic, 0 transient), data = 4-byte lib hash (LE); line B
    ZB_CMD_GLUE,        // data = JSON {"op":"map"|"binds"|"reporting"|"bind"|"unbind"|"report",...} -> zb_glue_cmd (diagnostics, map)
    ZB_CMD_SET,         // ieee, nwk = endpoint (0 = default), data = JSON values {"status":"on"}
} zb_cmd_t;
esp_err_t zb_cmd_post(zb_cmd_t cmd, uint64_t ieee, uint16_t arg, const void *data, uint16_t len);

void zb_core_lock(void);
void zb_core_unlock(void);
int zb_dev_count(void);
zb_device_t *zb_dev_at(int i);
zb_device_t *zb_dev_find(uint64_t ieee);
zb_device_t *zb_dev_find_nwk(uint16_t nwk);
void zb_ieee_str(uint64_t ieee, char out[17]);
bool zb_ieee_parse(const char *s, uint64_t *out);
const char *zb_iv_name(uint8_t iv);
cJSON *zb_dev_json(const zb_device_t *d, bool full); // §4 DEV (+ ep list when full)
cJSON *zb_api_devices_json(void);                     // {"devices":[DEV...]}
cJSON *zb_api_device_json(uint64_t ieee);             // DEV + ep, NULL if unknown

// Sending from the core task (handlers, interview)
const zb_adapter_ops_t *zb_core_adapter(void);
uint8_t zb_core_tsn(void);
esp_err_t zb_core_send_zcl(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len);
esp_err_t zb_core_send_group(uint16_t group, uint8_t src_ep, uint16_t cluster, const uint8_t *zcl, uint16_t len); // APS multicast (dst ep 0xFF)
esp_err_t zb_core_save(const zb_device_t *d);
uint8_t zb_core_permit_left(void);
esp_err_t zb_permit_join(uint8_t seconds);   // any task; 0 = close
void zb_core_set_max_devices(uint16_t n);     // live, any task (no new joins above the limit)
void zb_core_force_new_network(void);        // before xzg_zigbee_start(): discard zbNet, form a new network
void zb_core_forget_network(void);           // radio changed (adapter/port/URL): drop zbNet, next start adopts the NCP network

// Optional hooks implemented by other lines (weak; NULL when not linked)
void zb_hook_aps_rx(zb_device_t *d, const zb_evt_t *e) __attribute__((weak));          // line D: ZCL -> properties
void zb_hook_device_event(const zb_device_t *d, const char *event) __attribute__((weak)); // C/D/E: joined/interviewFinished/left/updated
void zb_hook_status(void) __attribute__((weak));
// Integration glue (src/zb_glue.c, weak): start of library/MQTT wiring, ZB_CMD_SET, 100 ms tick (core task)
void zb_glue_init(const char *lib_url) __attribute__((weak));
void zb_glue_set(zb_device_t *d, uint8_t ep, const char *json) __attribute__((weak));
void zb_glue_tick(void) __attribute__((weak));
void zb_glue_cmd(const char *json) __attribute__((weak));
void zb_hook_zdo_rx(zb_device_t *d, const zb_evt_t *e) __attribute__((weak)); // every ZDO response (d NULL: coordinator/unknown)
// Zigbee groups (core/groups.c): action of a group = homed groupAction, one frame per key, APS multicast; returns the
// number of commands (<0 = nothing applicable). Called from the core task (MQTT set, REST).
int zb_glue_group_set(uint16_t id, const cJSON *values) __attribute__((weak));
// Diagnostics/map (src/zb_diag.c), JSON for the REST API; call from any task (they lock the core)
cJSON *zb_diag_device_json(uint64_t ieee); // {"binds":[..],"reporting":[..],"neighbors":[..],"ts":{..}}
cJSON *zb_diag_map_json(void);             // {"ts","busy","nodes":[..],"links":[..]}
void zb_diag_tick(void);
bool zb_diag_on_zcl(zb_device_t *d, const zb_evt_t *e); // true = consumed (read reporting config rsp)                                        // network/permit status changed
