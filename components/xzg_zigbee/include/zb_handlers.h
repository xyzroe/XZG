#pragma once
#include <stdint.h>
#include "cJSON.h"
#include "zb_types.h"
// Property/action handlers by homed name, see docs/ZIGBEE_INTERFACES.md §3.1, D8
// zcl/len = the complete ZCL frame (header + payload) as received from APS.
// A property handler writes UNSUFFIXED keys ("status", "battery") into `state`; the dispatcher adds "_<ep>".
typedef void (*zb_prop_fn)(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *state);
// Returns 0 when a command was sent, <0 on bad value / not applicable. The state key being set is
// available via zb_handlers_cur_key() (actions like thermostat/tuyaDataPoints serve several keys).
typedef int (*zb_action_fn)(zb_device_t *d, uint8_t ep, const cJSON *value);
zb_prop_fn zb_prop_find(const char *name);
zb_action_fn zb_action_find(const char *name);

// ---- line D extensions (additive; all calls from the zb core task only, D6) ----
// Core sends a ZCL frame (APS data request, profile 0x0104, src ep 1). Return 0 = queued.
typedef int (*zb_tx_fn)(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len);
void zb_handlers_set_tx(zb_tx_fn fn);
// Description options object ("o" in §3.1) for a device, NULL if none. Device options (d->options) win.
typedef const cJSON *(*zb_desc_opt_fn)(const zb_device_t *d);
void zb_handlers_set_desc_opt(zb_desc_opt_fn fn);

// Incoming ZCL frame from (d, ep, cluster). `props` = NULL-terminated property names from the description
// for this endpoint, or NULL = generic mode (handlers chosen by cluster, §3.3). Values are merged into
// d->state (created if NULL), keys suffixed "_<ep>" when the device has the cluster on several endpoints
// (or option "multiEp":true). Returns the number of keys whose value changed (0 = nothing to publish).
// Event-like keys ("action", "event", "scene") always count as changed.
int zb_handlers_rx(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, const char *const *props);
// Property reset timers, homed option "<property>ResetTimeout" (s) for ANY property; "<...>ResetTimeout_<ep>" wins.
// zb_handlers_rx() re-arms the timer of every non-event key it touched (also unchanged values). The value falls back
// to the homed resetValue(): false, or "stop" for sirenMode; lumiData/warning timeouts reset occupancy/sirenMode+strobe.
// Core: every tick call zb_handlers_reset_due(now,...) until 0, then zb_handlers_reset_apply(d, key) -> publish if true.
uint32_t zb_handlers_reset_timeout_ms(const zb_device_t *d, const char *key); // 0 = no reset option for this key
void zb_handlers_reset_restore(const zb_device_t *d); // arm keys still active (restored from flash, options changed)
int zb_handlers_reset_due(uint32_t now, uint64_t *ieee, char *key, size_t ks); // 1 = one expired timer popped
bool zb_handlers_reset_apply(zb_device_t *d, const char *key);                 // true = value changed
void zb_handlers_reset_forget(uint64_t ieee);                                  // device removed / options changed

// Apply MQTT/API set {"status":"on","level_2":100}. `actions` = NULL-terminated action names from the
// description (NULL = generic, chosen by key + clusters). ep: default endpoint (0 = first endpoint
// with the cluster). Returns number of commands sent, <0 if nothing was applicable.
int zb_handlers_set(zb_device_t *d, uint8_t ep, const cJSON *values, const char *const *actions);
const char *zb_handlers_cur_key(void);

// Generic mode (no description) = homed DeviceList::recognizeDevice(): one entry per in-cluster with the
// properties, bind, reportings and exposes (homed-common names). The single source for rx, bind/report and discovery.
enum { ZB_GEN_ANY, ZB_GEN_BATTERY, ZB_GEN_MAINS };
typedef struct { uint16_t attr; uint8_t type; uint16_t min, max; uint32_t change; } zb_generic_rep_t;
typedef struct {
  uint16_t cluster; uint8_t when;     // ZB_GEN_*: homed batteryPowered() condition
  const char *const *props;           // NULL-terminated property handler names
  const char *const *exposes;         // NULL-terminated expose names, NULL = none (part of another expose)
  uint8_t bind, n_rep; zb_generic_rep_t rep[3];
} zb_generic_t;
const zb_generic_t *zb_generic_find(const zb_device_t *d, uint16_t cluster); // d NULL = ignore the power condition
bool zb_generic_light(const zb_device_t *d); // on/off expose is "light" (homed recognizeLight)
// Generic mode: property names for an in-cluster (NULL-terminated, static), NULL if none.
const char *const *zb_handlers_generic_props(uint16_t cluster);
