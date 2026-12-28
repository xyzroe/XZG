// auto_api.c - /api/auto* REST handlers (A4). STEP-0 STUB: registers nothing.
#include "auto_api.h"

esp_err_t auto_api_register(httpd_handle_t server) { (void)server; return ESP_OK; }

// Weak placeholders so A3's glue links before A4 lands; A4 implements them in mqtt.c and DELETES these.
__attribute__((weak)) int mqtt_auto_publish(const char *topic, const char *payload, int qos, bool retain)
{ (void)topic; (void)payload; (void)qos; (void)retain; return -1; }
__attribute__((weak)) bool mqtt_auto_connected(void) { return false; }
__attribute__((weak)) void mqtt_auto_resubscribe(void) {}
__attribute__((weak)) void mqtt_auto_state(void) {}
