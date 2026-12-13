#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "cJSON.h"
#include "zb_adapter.h"
// Public entry of the component. fs_root: directory (a mounted filesystem, must stay valid) for the device database
// and the library cache; NULL = "/zigbee".
typedef struct { zb_adapter_type_t adapter; zb_transport_cfg_t transport; uint8_t channel; const char *lib_url; uint16_t max_devices; const char *fs_root; } xzg_zigbee_config_t;
esp_err_t xzg_zigbee_start(const xzg_zigbee_config_t *cfg);
cJSON *xzg_zigbee_status_json(void); // §4 status object, caller frees
