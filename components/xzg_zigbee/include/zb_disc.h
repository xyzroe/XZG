#pragma once
#include <stdint.h>
#include "zb_types.h"
// Discovery hooks, see docs/ZIGBEE_INTERFACES.md §5
typedef struct { const char *name; uint8_t ep; const char *type, *unit, *cls, *access; float min, max, step; const char *const *enums; } zb_expose_t;
typedef void (*zb_expose_cb_t)(const zb_device_t *d, const zb_expose_t *x, void *arg);
void zb_expose_list(const zb_device_t *d, zb_expose_cb_t cb, void *arg);
void zb_disc_publish(const zb_device_t *d);
void zb_disc_remove(uint64_t ieee);
