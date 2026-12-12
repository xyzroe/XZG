#pragma once
#include "esp_http_server.h"
// REST /api/zigbee/*, see docs/ZIGBEE_INTERFACES.md §4
esp_err_t zb_http_register(httpd_handle_t server);
