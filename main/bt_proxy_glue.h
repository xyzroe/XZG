// BLE proxy glue: config (NVS key "bleCfg"), start/stop, status JSON. Component: xyzroe/xzg_btproxy_esphome (git dependency)
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

typedef struct
{
  bool bleEnbl;           // default OFF
  char bleKey[65];        // Noise key base64, empty = plaintext
  uint8_t bleMode;        // 0 passive / 1 active
  uint16_t bleScanInt;    // ms
  uint16_t bleScanWin;    // ms
  uint8_t bleMaxConn;     // 1..3, default 2
  uint8_t bleMaxCli;      // 1..3, default 2
  int8_t bleRssiMin;
  uint16_t bleDedupMs;
  uint16_t bleRateMax;    // adv/s
  uint16_t bleBatchMs;
  char bleAllow[201];
  char bleDeny[201];
} BtProxyConfigStruct;

extern BtProxyConfigStruct btProxyCfg;

void serializeBtProxyConfigToJson(const BtProxyConfigStruct *c, cJSON *obj);
void deserializeBtProxyConfigFromJson(BtProxyConfigStruct *c, const cJSON *obj);
void loadBtProxyConfig(BtProxyConfigStruct *c);
void saveBtProxyConfig(const BtProxyConfigStruct *c);

void bt_proxy_glue_start(void); // call once at boot after the network is up; starts only when bleEnbl
cJSON *bt_proxy_status_json(void);
int bt_proxy_clients(void); // connected ESPHome API clients (0 when stopped)
void bt_proxy_glue_mdns(void); // adds _esphomelib._tcp :6053 (only when bleEnbl); call after mdns_init
