// Binds /api/zigbee/* (xzg_zigbee_coordinator api/zb_http.c) to the web login and the zbCfg settings
#pragma once
#include "sdkconfig.h"
#if CONFIG_XZG_ZIGBEE
#include "esp_http_server.h"
#include "cJSON.h"

esp_err_t zigbee_api_register(httpd_handle_t server);
// /saveParams page API_PAGE_ZIGBEE: cfg = zbCfg overlaid with the form; NULL = saved, else the error text
// form keys that are not settings: zbPanId, zbExtPanId, zbNetKey (hex, "" = generate) for the network to form when the radio
// has none; zbNewNet=1 = the user confirmed to overwrite the network the radio holds
const char *zigbee_cfg_save(const cJSON *cfg, const cJSON *form, bool *restart);
const char *zigbee_cfg_check(const cJSON *cfg); // the checks of zigbee_cfg_save without the network fields, nothing written; NULL = ok
#endif
