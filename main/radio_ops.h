// Radio tools: NV erase (network reset) and IEEE address read/change, per UART, bridge or local coordinator mode.
// /api/radioops/caps|status|erase|ieee + SSE "radioops". Chip logic: xzg_radio_component (zb_nv.h, zb_ieee.h).
// One op at a time, shared with the channel scan and the flasher. Pure logic: radio_ops_logic.h.
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t radio_ops_register(httpd_handle_t server);
bool radio_ops_busy(void); // an op runs (any UART)
