#pragma once
#include <stdint.h>
#include "esp_err.h"
// Device library client, see docs/ZIGBEE_INTERFACES.md §3
#define ZB_LIB_SCHEMA 1
typedef struct zb_desc zb_desc_t;
uint32_t zb_lib_hash(const char *manuf, const char *model); // FNV-1a32(lower(manuf)+0x1f+model)
esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model);
const zb_desc_t *zb_lib_get(uint32_t hash);
void zb_lib_release(const zb_desc_t *d);
