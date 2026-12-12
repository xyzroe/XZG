// Zigbee local coordinator glue: config (NVS key "zbCfg"), start, UART ownership. Component: components/xzg_zigbee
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
  bool zbHaDisc;
  bool zbHomedDisc;
  uint8_t zbTxPower;
  char zbHomedPrefix[24]; // HOMEd prefix; empty = same as the MQTT page (homedPrefix)
  char zbHaPrefix[32]; // HA discovery prefix; empty = same as the MQTT page (haPrefix)
} ZigbeeConfigStruct;

extern ZigbeeConfigStruct zbCfg;

void serializeZigbeeConfigToJson(const ZigbeeConfigStruct *c, cJSON *obj);
void deserializeZigbeeConfigFromJson(ZigbeeConfigStruct *c, const cJSON *obj);
void loadZigbeeConfig(ZigbeeConfigStruct *c);
void saveZigbeeConfig(const ZigbeeConfigStruct *c);

void zigbee_glue_start(void);       // after network + MQTT; no-op when zbMode == 0
bool zigbee_glue_owns_uart(int n); // n = 1|2; true: uarts.c must not start a bridge on it
void zigbee_mqtt_connected(void);                                              // main/mqtt.c on connect
bool zigbee_mqtt_data(const char *topic, int tlen, const char *data, int dlen); // true = consumed
cJSON *zigbee_status_json(void);
