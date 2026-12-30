#ifndef WIFI_H
#define WIFI_H

#include "config.h"
#include "cJSON.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_err.h"

#include "mqtt.h"
#include "webserver.h"
#include "uarts.h"
#include "const/keys.h"
#include "const/version.h"

#include "esp_netif_br_glue.h"
bool start_wifi(void);
// Creates the AP as a port of the Ethernet bridge (call before the bridge netif is attached).
esp_err_t wifi_bridge_add_ap_port(esp_netif_br_glue_handle_t glue);
void wifi_start_ap(void);
// Starts AP if neither Ethernet nor Wi-Fi STA is connected after a delay.
void wifi_schedule_ap_fallback(void);
void wifi_network_up(void); // link/IP is back: the fallback AP goes off when nobody uses it
esp_err_t wifi_scan_start(void);
cJSON *wifi_scan_results(void);
int wifi_get_rssi(void);
void wifi_apply_tx_power(void); // networkCfg.wifiPwr now (Wi-Fi running) or at the next start
int wifi_get_tx_power(void);    // esp_wifi_get_max_tx_power in 0.25 dBm units, -1 = Wi-Fi off
// Access point state for the status page; false while the AP is off.
bool wifi_ap_status(char *ssid, size_t ssid_len, uint8_t *channel, int *clients, bool *secured, bool *bridged);

const char *getWifiMacAddress();
const char *getWifiIpAddress();
const char *getWifiSubnetMask();
const char *getWifiGateway();
const char *getWifiDns1();
const char *getWifiDns2();
const char *getWifiIPv6Address();

#endif // WIFI_H