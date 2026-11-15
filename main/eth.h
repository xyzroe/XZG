#ifndef ETH_H
#define ETH_H

#include "esp_eth_mac.h"
#include "esp_eth_phy.h"
#include "esp_eth_com.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_event.h"

#include "driver/gpio.h"
#include "driver/periph_ctrl.h"
#include "driver/timer.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_err.h"
#include "esp_log.h"

#include "mqtt.h"
#include "webserver.h"
#include "uarts.h"
#include "eth.h"
#include "const/hw.h"
#include "const/keys.h"
#include "const/version.h"
// #include "const/zones.h"

typedef struct
{
    eth_esp32_emac_config_t esp32_emac_config;
    eth_phy_config_t phy_config;
} EthernetConfig;

// esp_eth_handle_t eth_handle = NULL;

// Function declarations
static void eth_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
static void got_ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
bool start_ethernet(EthConfig config, bool with_restart); //, esp_eth_handle_t *eth_handle, esp_netif_t **eth_netif);

const char *getEthMacAddress(); // esp_eth_handle_t *eth_handle);
uint8_t getEthSpeed();
const char *getEthIpAddress();
const char *getEthSubnetMask();
const char *getEthGateway();
const char *getEthDns1();
const char *getEthDns2();
const char *getEthIPv6Address();

#endif // ETH_H