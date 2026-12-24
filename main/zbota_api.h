#pragma once
#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "esp_http_server.h"

// /api/zbota/* - upload of Zigbee OTA images, start/cancel, status + SSE "zb_ota" (docs/ZIGBEE_OTA_PLAN.md 5.2, 7)
esp_err_t zbota_api_register(httpd_handle_t server);
#endif
