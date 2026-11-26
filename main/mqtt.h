#ifndef MQTT_H
#define MQTT_H

#include <stdbool.h>
#include "esp_log.h"
#include "mqtt_client.h"

void mqtt_start(void);
void mqtt_suspend(bool on); // pause/resume all publishes (flash mode)

typedef struct
{
    uint32_t connected_ms; // uptime (ms) of the connect, 0 = not connected
    uint32_t published;
    uint32_t received;
} mqtt_stats_t;
void mqtt_stats(mqtt_stats_t *out);

#endif // MQTT_H
