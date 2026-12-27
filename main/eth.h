#ifndef ETH_H
#define ETH_H

#include "config.h"
#include "esp_eth_mac.h"
#include "esp_eth_phy.h"
#include "esp_eth_com.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_event.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_err.h"
#include "esp_log.h"

#include "mqtt.h"
#include "webserver.h"
#include "uarts.h"
#include "eth.h"
#include "const/keys.h"
#include "const/version.h"
// #include "const/zones.h"

// Probe a config: install driver (PHY ID read over MDIO), then uninstall. ESP_OK = PHY answered.
esp_err_t eth_probe(const EthConfig *cfg);
// Start Ethernet with netif, DHCP or static IP from networkCfg.
bool eth_start(const EthConfig *cfg);

const char *getEthMacAddress();
uint8_t getEthSpeed();
const char *getEthIpAddress();
const char *getEthSubnetMask();
const char *getEthGateway();
const char *getEthDns1();
const char *getEthDns2();
const char *getEthIPv6Address();

// The netif that carries the LAN address (the bridge netif in bridge mode); NULL before eth_start()
esp_netif_t *eth_get_netif(void);

#endif // ETH_H