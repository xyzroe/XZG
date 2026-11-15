#ifndef WIFI_H
#define WIFI_H

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_err.h"

#include "mqtt.h"
#include "webserver.h"
#include "uarts.h"
#include "const/hw.h"
#include "const/keys.h"
#include "const/version.h"

// Function declarations
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
static void ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
bool start_wifi(bool with_restart);

const char *getWifiMacAddress();
const char *getWifiIpAddress();
const char *getWifiSubnetMask();
const char *getWifiGateway();
const char *getWifiDns1();
const char *getWifiDns2();
const char *getWifiIPv6Address();

#endif // WIFI_H