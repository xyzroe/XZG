// automation_hooks.h - producer hooks of the automations glue (implemented in main/automation_glue.c).
// Each runs in a foreign task (zb_core, BLE parser, IR worker): copies the data and posts it to the automations
// queue with xQueueSend(.., 0). Never blocks, never calls back into the producing component.
#pragma once
#include <stddef.h>
#include "sdkconfig.h"
#if CONFIG_XZG_AUTOMATION && CONFIG_XZG_ZIGBEE
#include "xzg_zigbee.h"
void au_glue_zb_change(const zb_change_t *c);
#endif
#if CONFIG_XZG_AUTOMATION && CONFIG_XZG_BLE_PARSE
#include "xzg_ble.h"
void au_glue_ble_change(const ble_change_t *c);
#endif
#if CONFIG_XZG_AUTOMATION && CONFIG_XZG_IR
void au_glue_ir_received(const char *json, size_t n);   // JSON of T/ir/received (not zero terminated)
void au_glue_ir_event(const char *event, const char *json); // IR notify (SSE) events: send errors of rule actions
#endif
