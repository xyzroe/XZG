#ifndef BACKUP_H
#define BACKUP_H

#include "esp_http_server.h"

// Settings backup / restore as one JSON file:
//   GET  /backup  -> {"format":"xzg-backup","version":1,"deviceId":..,"cfg":{<nvs key>:<its JSON>,...},"bleDevices":<devices.json with keys>}
//   POST /restore  (same JSON as body) -> writes the known config keys back to NVS and reboots
esp_err_t backup_register(httpd_handle_t server);

#endif // BACKUP_H
