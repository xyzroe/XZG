// automation_api.h - automations REST + MQTT (FROZEN CONTRACT, step 0 of automation v1). Implementation: A4
// (main/automation_api.c for REST, main/mqtt.c for the MQTT functions below).
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

// Registers /api/automation, /api/automation/rules, /check, /run, /rule, /cfg, /safe, /log through access_register().
// Called from api.c BEFORE the "/api" and "/*" handlers (wildcard matcher, first match wins).
// Every POST requires header "X-XZG: 1"; an Origin header, when present, must match Host.
esp_err_t au_api_register(httpd_handle_t server);

// ---- implemented in main/mqtt.c (A4), called by automation_glue (A3)
// Non-blocking publish (esp_mqtt_client_enqueue). Refuses (<0) when disconnected/suspended or when topic is
// under <mqttCfg.topic>/cmd/. topic is absolute. Returns msg id >= 0 on success.
int mqtt_au_publish(const char *topic, const char *payload, int qos, bool retain);
bool mqtt_au_connected(void);
// The rule set changed: (re)subscribe au_glue_mqtt_topics() (old ones may stay subscribed until reconnect).
// Never blocks: only flags + notifies the mqtt_pub task, which does the (blocking) esp_mqtt_client_subscribe().
void mqtt_au_resubscribe(void);
// Engine state changed: publish retained <topic>/automation {"on":..,"safe":..,"drops":..} (no-op when disconnected).
void mqtt_au_state(void);
