#ifndef NET6_H
#define NET6_H
// IPv6 for every XZG interface, in one place (issue #102). Meant to stay the single owner of IPv6 state so that Matter /
// a Thread border router can be added later on top of it without touching eth.c / wifi.c again:
//  - per interface mode: auto (SLAAC from RA + RDNSS + stateless DHCPv6), static (address/prefix, gateway, DNS) or
//    link-local only; a global switch turns IPv6 off completely (no link-local either).
//  - lwIP hooks (custom, sdkconfig.defaults): LWIP_HOOK_IP6_ROUTE + LWIP_HOOK_ND6_GET_GW give the static prefix length and
//    gateway (lwIP itself only knows /64 and routers from RA) and a small route table for later (Thread prefixes via a
//    BR); LWIP_HOOK_DNS_EXTERNAL_RESOLVE asks AAAA first when no interface has an IPv4 address (IPv6-only networks).
//    NOTE for OpenThread later: OT's BR also implements lwip_hook_dns_external_resolve -> merge into this file then.
//  - multicast group helpers (MLD; the ESP32 EMAC MAC filter for ff02::1 and joined groups is programmed by the IDF 6.1
//    Ethernet glue, see docs/IPV6.md).
//  - "has a usable address" = IPv4 or a preferred ULA/global IPv6 address, used instead of "got IPv4". Link-local alone
//    does not count (a switch without DHCP/RA must not take the fallback AP away), but services listen on it anyway.
//  - inbound guard (ip6LanOnly, default on): a peer with a global IPv6 address outside the device's own on-link prefixes
//    is refused for every service, so a device that gets a public address does not become reachable from the Internet.
// Not here (yet): stateful DHCPv6 (lwIP 2.x in ESP-IDF 6.1 only has a stub), DHCPv6-PD, RA sending, IPv6 on the AP
// beyond link-local.
#include <stdbool.h>
#include <stddef.h>
#include "esp_netif.h"
#include "cJSON.h"
#include "config.h"
#include "utils/ip6util.h"

#define NET6_MAX_ROUTES 4

extern NetworkConfigStruct networkCfg;

// Called once before any interface starts (registers the GOT_IP6 handler).
void net6_init(void);
// Link of `n` came up (ETH link, STA associated, AP started): link-local + mode of `cfg` (cfg NULL = link-local only,
// for the AP). Safe to call repeatedly.
void net6_link_up(esp_netif_t *n, const Net6IfCfg *cfg);
// Config validation for the save path: NULL = fine, else an error text.
const char *net6_validate(const NetworkConfigStruct *c);

// true when `n` has a preferred IPv6 address (link-local counts when `global_only` is false)
bool net6_netif_has_addr(esp_netif_t *n, bool global_only);
// true when `n` is up and has IPv4 or a preferred ULA/global IPv6 address: replaces the "got an IPv4 lease" checks
bool net6_netif_usable(esp_netif_t *n);
// Same for any interface (STA, ETH/bridge)
bool net6_any_usable(void);
// Inbound guard for peers (see header comment). Mapped IPv4, link-local, ULA and loopback are always local.
bool net6_peer_is_local(const ipu_addr_t *peer);

// Text helpers. `out` >= 50 bytes. First preferred global (else ULA, else link-local with %zone) address of `n`.
bool net6_netif_best_addr(esp_netif_t *n, char *out, size_t len);
// Status for the API: {"en":true,"eth":{...},"wifi":{...},"dns":[...]} into `obj` under "ip6".
void net6_status_json(cJSON *obj);

// Resolves an IPv4/IPv6 literal (optional [] and %zone) or a host name (A or AAAA, AAAA first on IPv6-only networks)
// into `out` with `port`. A link-local IPv6 without zone gets the default interface as scope. 0 on success.
int net6_resolve(const char *host, uint16_t port, int socktype, struct sockaddr_storage *out, socklen_t *len);

// Multicast (Matter needs ff02::fb, ff05::/16 groups etc.)
esp_err_t net6_join_group(esp_netif_t *n, const char *group);
esp_err_t net6_leave_group(esp_netif_t *n, const char *group);

// Route table for later (e.g. Thread mesh prefix -> via the BR address on `n`); via NULL = on-link on `n`.
esp_err_t net6_route_add(const char *prefix, uint8_t len, esp_netif_t *n, const char *via);
void net6_route_clear(void);

#endif
