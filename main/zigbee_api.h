// Binds /api/zigbee/* (xzg_zigbee_coordinator api/zb_http.c) to the web login and the zbCfg settings
#pragma once
#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "esp_http_server.h"
#include "cJSON.h"

esp_err_t zigbee_api_register(httpd_handle_t server);
// /saveParams page API_PAGE_ZIGBEE: cfg = zbCfg overlaid with the form; NULL = saved, else the error text
const char *zigbee_cfg_save(const cJSON *cfg, bool new_net, bool *restart);
#endif
