#pragma once
// Per-attribute read status for the web UI (task 3): which attributes answered, which the device reports as
// unsupported, which timed out and which were never read. Pure logic (cJSON + ZCL parser), host-testable.
#include <stdint.h>
#include <stddef.h>
#include "cJSON.h"
// Standard attributes worth reading for an in-cluster (as used by homed properties). Returns count (<= max).
int zb_attrs_known(uint16_t cluster, uint16_t *out, int max);
// Entry in `arr` for (ep, cluster, attr): created with st "notRead" when missing.
cJSON *zb_attrs_entry(cJSON *arr, uint8_t ep, uint16_t cluster, uint16_t attr);
// Mark entry as sent at time `now_ms` (st "pending").
void zb_attrs_pending(cJSON *arr, uint8_t ep, uint16_t cluster, uint16_t attr, uint32_t now_ms);
// Read Attributes Response / Report payload (after ZCL header): kind = 0x01 or 0x0A. ts = unix time.
// Status 0 -> "ok" + type + value, 0x86 -> "unsupported", other -> "error" + status. Returns attributes parsed or -1.
int zb_attrs_apply(cJSON *arr, uint8_t ep, uint16_t cluster, uint8_t kind, const uint8_t *p, size_t n, double ts);
// "pending" entries older than timeout_ms -> "timeout". Returns number changed.
int zb_attrs_expire(cJSON *arr, uint32_t now_ms, uint32_t timeout_ms);
