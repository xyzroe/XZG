#pragma once
#include <stdint.h>
#include "cJSON.h"
#include "zb_types.h"
// Property/action handlers by homed name, see docs/ZIGBEE_INTERFACES.md §3.1, D8
typedef void (*zb_prop_fn)(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *state);
typedef int (*zb_action_fn)(zb_device_t *d, uint8_t ep, const cJSON *value);
zb_prop_fn zb_prop_find(const char *name);
zb_action_fn zb_action_find(const char *name);
