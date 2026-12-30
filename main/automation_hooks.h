// automation_hooks.h - producer hooks of the automations glue (implemented in main/automation_glue.c).
// Each runs in a foreign task (zb_core, BLE parser, IR worker): copies the data and posts it to the automations
// queue with xQueueSend(.., 0). Never blocks, never calls back into the producing component.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#include "sdkconfig.h"
#if CONFIG_XZG_AUTOMATION
// device button released (per.c btn_task): press = "click" / "double" / "long"
void au_glue_button(const char *press);
// true while a loaded rule uses press "double": per.c then waits 400 ms for a second click before a single click
bool au_glue_wants_double(void);
// the primary network interface may have changed (eth <-> wifi): AU_K_LINK is checked at once, not at the next 1 s tick
void au_glue_net_primary_changed(void);
#else
static inline void au_glue_button(const char *press) { (void)press; }
static inline bool au_glue_wants_double(void) { return false; }
static inline void au_glue_net_primary_changed(void) {}
#endif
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
