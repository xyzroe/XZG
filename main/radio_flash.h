#pragma once
// Radio (Zigbee / Thread chip) firmware flashing from the gateway (owner: task-D). Built with CONFIG_XZG_ZIGBEE_RADIO_FLASH.
// One job at a time, streamed (URL over HTTPS or browser upload) into zb_flash_* of the coordinator component; the
// UART is taken exclusively (coordinator / bridges stopped), progress on SSE "radio_fw" and GET /api/radiofw/status.
// HTTP (all behind access_register = login + IP lists; POSTs need the header "X-Confirm: radio"):
//   GET  /api/radiofw/status                  -> {"state","pct","done","total","uart","msg","file":{...},"check":{...}}
//   POST /api/radiofw/start?uart=N            body JSON {"url","kind","type","chip","baud","force"} -> 202 / 409 / 400
//   POST /api/radiofw/upload?uart=N&pass=check|write&kind=hex|gbl|bin&baud=B&force=0|1[&crc=HEX]  body = the file
//   POST /api/radiofw/abort
#include <stdbool.h>
#include "sdkconfig.h"
#include "cJSON.h"
#include "esp_http_server.h"

#if CONFIG_XZG_ZIGBEE_RADIO_FLASH
esp_err_t radio_flash_register(httpd_handle_t server);
bool radio_flash_busy(int uart_idx);     // a job holds this UART (radio_info / bridges must not touch it); -1 = any UART
cJSON *radio_flash_status_json(void);    // same object as GET /api/radiofw/status; NULL on OOM
#else
static inline esp_err_t radio_flash_register(httpd_handle_t server) { return ESP_OK; }
static inline bool radio_flash_busy(int uart_idx) { return false; }
static inline cJSON *radio_flash_status_json(void) { return NULL; }
#endif
