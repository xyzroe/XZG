#ifndef MQTT_H
#define MQTT_H

#include <stdbool.h>
#include "esp_log.h"
#include "mqtt_client.h"

void mqtt_start(void);
void mqtt_suspend(bool on); // pause/resume all publishes (flash mode)
int mqtt_reconnect_now(void); // drop the connection and connect again (automation action); -1 = not connected

typedef struct
{
    uint32_t connected_ms; // uptime (ms) of the connect, 0 = not connected
    uint32_t published;
    uint32_t received;
} mqtt_stats_t;
void mqtt_stats(mqtt_stats_t *out);

// Log sink (netlog.c): QoS 0, not retained, through the existing client. Drops (returns false)
// while not connected or suspended (flash mode). Must not be called from the vprintf hook itself.
bool mqtt_log_ready(void);
bool mqtt_publish_log(const char *topic, const char *data, int len);
const char *mqtt_base_topic(void);
// MQTT page saved with only the discovery switches changed: announce now (no reboot); zigbee discovery polls mqttCfg itself
void mqtt_discovery_apply(void);
char *mqtt_ha_device_json(void); // the shared HA "dev" block as text, free() it
int mqtt_zb_publish(const char *topic, const char *data, int len, int qos, int retain); // zigbee (zb_mqtt_io_t)
int mqtt_zb_subscribe(const char *topic, int qos);

#endif // MQTT_H
