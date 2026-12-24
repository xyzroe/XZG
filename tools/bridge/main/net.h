// Bridge network bring-up: ETH (imported hw-config eth{}), Wi-Fi STA (imported network-config), DHCP or static,
// fallback AP "XZG-BRIDGE-XXXX" (open, 192.168.4.1) after 60 s without an IP, SNTP for TLS. Event driven.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#define NET_AP_AFTER_MS 60000

/* network/hw: imported blobs (may be NULL -> ETH skipped / STA skipped). Copies what it needs. */
void net_start(const cJSON *network, const cJSON *hw);
/* blocks until an IP is up (ETH or STA) or timeout; true = up */
bool net_wait_ip(uint32_t timeout_ms);
/* waits for SNTP (system time > 2024); true = synced */
bool net_wait_time(uint32_t timeout_ms);
/* Wi-Fi client and access point off (saves the current peaks) / on again; no-op when Wi-Fi was never started */
void net_radio(bool on);
/* PHY that answered, "-" = no Ethernet */
const char *net_phy(void);
/* "eth 192.168.1.20" / "wifi ..." / "ap 192.168.4.1" / "-" */
void net_describe(char *out, int len);
