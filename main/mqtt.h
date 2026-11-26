#ifndef MQTT_H
#define MQTT_H

#include <stdbool.h>
#include "esp_log.h"
#include "mqtt_client.h"

void mqtt_start(void);
void mqtt_suspend(bool on); // pause/resume all publishes (flash mode)

#endif // MQTT_H
