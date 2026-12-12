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
// occupancy reset (option occupancyResetTimeout, s; homed semantics): ms after which a true "occupancy*" state
// must fall back to false (0 = no reset / nothing true); zb_handlers_occupancy_clear() sets them false, returns count.
uint32_t zb_handlers_occupancy_reset_ms(const zb_device_t *d);
int zb_handlers_occupancy_clear(zb_device_t *d);

// Apply MQTT/API set {"status":"on","level_2":100}. `actions` = NULL-terminated action names from the
// description (NULL = generic, chosen by key + clusters). ep: default endpoint (0 = first endpoint
// with the cluster). Returns number of commands sent, <0 if nothing was applicable.
int zb_handlers_set(zb_device_t *d, uint8_t ep, const cJSON *values, const char *const *actions);
const char *zb_handlers_cur_key(void);

// Generic mode: property names for an in-cluster (NULL-terminated, static), NULL if none.
const char *const *zb_handlers_generic_props(uint16_t cluster);
