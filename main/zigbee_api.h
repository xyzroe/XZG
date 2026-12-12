// Binds /api/zigbee/* (components/xzg_zigbee/api/zb_http.c) to the web login and the zbCfg settings
#pragma once
#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "esp_http_server.h"

esp_err_t zigbee_api_register(httpd_handle_t server);
#endif
