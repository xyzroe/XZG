#pragma once
#include <stdbool.h>
#include <stdint.h>
// MQTT T/zigbee/..., see docs/ZIGBEE_INTERFACES.md §5
void zb_mqtt_on_connect(void);                                   // subscribe + publish status
bool zb_mqtt_on_data(const char *topic, int tlen, const char *data, int dlen); // true = consumed
void zb_mqtt_publish_state(uint64_t ieee);
