#ifndef BLE_GLUE_H
#define BLE_GLUE_H
// Bluetooth LE glue: settings (NVS key "bleCfg"), start as proxy or parser, status, MQTT, web, backup. Component: xyzroe/xzg_ble_component
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"

enum { BLE_ROLE_OFF, BLE_ROLE_PROXY, BLE_ROLE_PARSE }; // one at a time, a change needs a restart

typedef struct
{
  uint8_t bleRole;        // BLE_ROLE_*, default off
  // proxy and parser
  uint16_t bleScanInt;    // ms
  uint16_t bleScanWin;    // ms
  int8_t bleRssiMin;
  // parser
  uint16_t bleAvail;      // minutes without an advertisement until a device is offline
  uint16_t blePubInt;     // s, shortest time between two states of one device, 0 = every change
  // proxy
  char bleKey[65];        // Noise key base64, empty = plaintext
  uint8_t bleMode;        // 0 passive / 1 active
  uint8_t bleMaxConn;     // 1..3, default 2
  uint8_t bleMaxCli;      // 1..4, default 2
  uint16_t bleDedupMs;
  uint16_t bleRateMax;    // adv/s
  uint16_t bleBatchMs;
  char bleAllow[201];
  char bleDeny[201];
} BleConfigStruct;

extern BleConfigStruct bleCfg;

void ble_cfg_to_json(const BleConfigStruct *c, cJSON *obj);
void ble_cfg_from_json(BleConfigStruct *c, const cJSON *obj); // absent keys = defaults
void loadBleConfig(BleConfigStruct *c);
esp_err_t saveBleConfig(const BleConfigStruct *c);

bool ble_glue_needs_stack(void);         // proxy or parser: NimBLE runs (bootgate.c starts it)
void ble_glue_start(void);                // once: BLE off at boot (frees the BT DRAM); proxy/parser from bootgate.c
void ble_glue_mdns(void);                 // proxy: _esphomelib._tcp :6053; call after mdns_init
void ble_glue_page_json(cJSON *obj);      // settings + bleParse (parser built in), GET /api?action=0&page=12
void ble_glue_root_status(cJSON *obj);    // bleOn, bleRole, bleCln (proxy) or bleDev (parser: devices online)
cJSON *ble_glue_status_json(void);        // proxy, /api?action=1&param=ble; the parser has /api/ble/status

// Parser. Built without it these do nothing
esp_err_t ble_glue_register(httpd_handle_t server); // /api/ble/*
void ble_glue_mqtt_connected(void);
void ble_glue_ha_birth(void);
char *ble_glue_export(void);               // devices with their keys as JSON, free() it; NULL = none
esp_err_t ble_glue_import(const char *json); // NULL = delete all. ESP_ERR_INVALID_ARG: bad data, nothing changed
#endif // BLE_GLUE_H
