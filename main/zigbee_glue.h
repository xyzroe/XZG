// Zigbee local coordinator glue: config (NVS key "zbCfg"), start, UART ownership. Component: https://github.com/xyzroe/xzg_zigbee_coordinator
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

typedef struct
{
  uint8_t zbMode;     // 0 off (bridge 6638), 1 local coordinator
  uint8_t zbAdapter;  // zb_adapter_type_t
  uint8_t zbUart;     // 0 remote tcp (zbUrl), 1 uart1, 2 uart2
  char zbUrl[64];     // tcp://host:port
  uint32_t zbBaud;
  uint8_t zbChannel;  // 11..26, 0 = auto
  char zbLibUrl[128]; // library base URL, empty = generic only
  uint16_t zbMaxDev;  // 1..400, default 150
  uint8_t zbTxPower;
} ZigbeeConfigStruct;

extern ZigbeeConfigStruct zbCfg;

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *obj);
void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *obj);
void loadZigbeeConfig(ZigbeeConfigStruct *c);
void saveZigbeeConfig(const ZigbeeConfigStruct *c);

void zigbee_glue_start(void);       // after network + MQTT; no-op when zbMode == 0
bool zigbee_glue_owns_uart(int n); // n = 1|2; true: uarts.c must not start a bridge on it
bool zigbee_uart_conflict(int n);  // n = 1|2; true: UARTn has no pins or is the USB bridge (systemCfg.workMode)
void zigbee_root_status(cJSON *root); // zb* fields of the root status (status bar / dashboard), docs/DASHBOARD.md
void zigbee_mqtt_connected(void);                                              // main/mqtt.c on connect
bool zigbee_mqtt_data(const char *topic, int tlen, const char *data, int dlen); // true = consumed
cJSON *zigbee_status_json(void);
