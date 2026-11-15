#ifndef OTA_H
#define OTA_H

#include "esp_http_server.h"

// POST /update with the raw file as body. Type is detected from content:
// ESP app image (0xE9 magic) -> next OTA slot; LittleFS image -> "littlefs" partition.
// Device restarts after a successful update.
esp_err_t ota_register(httpd_handle_t server);

#endif
