// Zigbee local coordinator glue: config (NVS key "zbCfg"), start, UART ownership. Component: https://github.com/xyzroe/xzg_zigbee_coordinator
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"

// Devices database: branch "ddb" of the component repository
#define ZB_LIB_REPO "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/"
#define ZB_LIB_URL_DEFAULT ZB_LIB_REPO "ddb"

typedef struct
{
  uint8_t zbAdapter;  // zb_adapter_type_t, only for the TCP line (a UART line takes it from the UART role)
  char zbUrl[64];     // tcp://host:port; used (= coordinator on over TCP) only while no UART is in local mode
  uint32_t zbBaud;
  uint8_t zbChannel;  // 11..26, 0 = auto
  uint16_t zbMaxDev;  // 1..400, default 150
  int8_t zbTxPower;    // dBm, valid when zbTxPowerSet
  bool zbTxPowerSet;   // false = radio firmware default (nothing sent)
} ZigbeeConfigStruct;

extern ZigbeeConfigStruct zbCfg;

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *obj);
void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *obj);
void zigbee_tx_power_parse(const cJSON *v, bool *set, int8_t *dbm); // zbTxPower: "default" / "-30".."30"; numbers (old 0..30) = default
void loadZigbeeConfig(ZigbeeConfigStruct *c);
esp_err_t saveZigbeeConfig(const ZigbeeConfigStruct *c);
uint32_t zigbee_effective_baud(int adapter); // zbBaud, or when 0 (auto) 460800 for ZBOSS, the measured one for EZSP on a UART, else 115200
void zigbee_ezsp_baud_found(uint32_t baud);  // auto baud of the EZSP NCP on the local UART

// Coordinator line (= zbPort of the Zigbee page): UART1|2 in local mode (hw config), else TCP when zbUrl is set, else off
enum { ZB_LINE_OFF = 0, ZB_LINE_UART1 = 1, ZB_LINE_UART2 = 2, ZB_LINE_TCP = 3 };
int zigbee_glue_line(void);
bool zigbee_line_bytes(uint32_t *rx, uint32_t *tx); // coordinator transport counters (rx: radio->host), false when not running
int zigbee_adapter_for_role(int role); // uart_role_t -> zb_adapter_type_t, -1 for raw
unsigned zigbee_max_devices(int setting); // zbMaxDev limited by PSRAM, flash and the build
bool zigbee_pairing_open(void);     // plain read for the LED task: permit join is open on the local coordinator
void zigbee_glue_start(void);       // after network + MQTT; no-op when the line is off
void zigbee_root_status(cJSON *root); // zb* fields of the root status (status bar / dashboard), docs/DASHBOARD.md
void zigbee_mqtt_connected(void);                                              // main/mqtt.c on connect
bool zigbee_mqtt_data(const char *topic, int tlen, const char *data, int dlen); // true = consumed
cJSON *zigbee_status_json(void);
const char *zigbee_lib_url(void); // ZB_LIB_URL_DEFAULT through the GitHub mirror (systemCfg.ghMirror)
void zigbee_lib_apply(void);       // live: after a change of the mirror
