# IPv6

XZG speaks IPv6 on Ethernet (ESP32 EMAC and W5500), Wi-Fi client, the Ethernet+AP bridge and (link-local only) on its own
access point. IPv4 and IPv6 run side by side. IPv6-only networks work too: nothing waits for an IPv4 lease. Issue #102.

## Settings (Network page)

| Setting | Default | Meaning |
|---|---|---|
| Enable IPv6 (`ip6En`) | on | Off = no IPv6 at all, not even link-local |
| Only local IPv6 clients (`ip6Lan`) | on | Refuses connections from **global** IPv6 addresses outside the device's own prefixes (see Security) |
| IPv6 mode per interface (`ethV6Mode`, `wifiV6Mode`) | Automatic | Automatic = SLAAC from router advertisements, DNS from RDNSS and stateless DHCPv6. Static = address/prefix, gateway, DNS below. Link-local only = `fe80::` only |
| Address/prefix (`ethIp6`, `wifiIp6`) | - | e.g. `2001:db8::10/64` or `fd00:1::10/64`; prefix defaults to /64 |
| Gateway (`ethGw6`, `wifiGw6`) | - | usually the router's link-local address, e.g. `fe80::1` |
| DNS (`ethDns6`, `wifiDns6`) | - | IPv6 DNS server; goes into the last DNS slot, IPv4 DNS 1/2 keep theirs |

Static IPv4 can be turned off by setting DHCP off and IPv4 address `0.0.0.0`: the interface then runs IPv6 only.
The Network page shows every address with its state (`dad` = duplicate address detection running, `old` = deprecated),
the routers learned from advertisements (or the static gateway) and the DNS servers in use. The same data is in
`GET /api?action=1&param=network` as `ip6`. MQTT state also carries `ip6`.
The Ethernet DNS fields on the status pages (`ethDns1`, `ethDns2`) show IPv6 servers as IPv6 too (e.g. `fe80::1` from RDNSS).

All keys live in the `network-config` NVS JSON. Missing keys mean the defaults above, so updating from an older version
needs no migration, and backups from older versions restore cleanly.

## What uses IPv6

- Web UI, API, SSE, WebSocket, file manager, OTA upload: `esp_http_server` listens dual-stack. Open `http://[address]/`.
  Link-local works from a computer on the same LAN: `http://[fe80::...%en0]/` (the zone is the computer's interface;
  some browsers do not accept zones, use curl or the ULA/global address then).
- Serial bridge TCP ports (Zigbee socket): one dual-stack socket per port.
- mDNS: AAAA records for every interface's addresses (`xzg.local` resolves to IPv6 too).
- DNS: RDNSS (one server) and stateless DHCPv6; on an IPv6-only network names are resolved AAAA first
  (lwIP's default is A first, which would pick unreachable IPv4 addresses).
- NTP: servers may be IPv6 literals or names; SNTP restarts when a routable IPv6 address arrives.
- MQTT broker: name or IPv6 literal (`2001:db8::5`; the URI gets the brackets). Reconnects on new IPv6 addresses.
- Firmware update check/download: plain getaddrinfo, so IPv6 works when the update server has AAAA records
  (GitHub release downloads do not have them today: on IPv6-only networks without NAT64 the update check fails).
- Network log targets (UDP/TCP syslog, HTTP): IPv6 literals, `[v6]` in URLs, AAAA names, `.local` via mDNS AAAA.
- XZG-MT helper: device list uses the IPv4 address, or the best IPv6 one on IPv6-only networks.
- Access lists accept IPv6 entries.

Not over IPv6: WireGuard (the component `fugo101/wireguard_lwip` 2.0.x has an IPv4-only underlay and IPv4 tunnel
addresses, so the tunnel waits for IPv4), the captive-portal DNS on the own AP (the AP gives IPv4 by DHCP; IPv6 there is
link-local only).

## Security

- Access lists (General page): entries may be IPv4 (`192.168.1.0/24`) or IPv6 (`2001:db8::/32`, `fe80::/10`,
  `fd00::/8`, single addresses). Native IPv6 clients go through the same allow and deny lists as IPv4 ones. An allow
  list that has only IPv4 entries therefore blocks every IPv6 client - add `fe80::/10` and your prefix if you want
  them. (Before #102 native IPv6 clients bypassed the deny list.)
- `ip6Lan` (on by default) applies to every service even when the lists are off: a client with a global IPv6 address
  is only accepted when it shares an on-link prefix with one of the device's own addresses (/64, or the static prefix).
  Link-local, ULA (`fc00::/7`) and IPv4 clients are not affected. So a device that gets a public IPv6 address from its
  router does not silently become reachable from the Internet if the router's firewall lets inbound IPv6 through.
  Turn it off only when you really reach the gateway from other networks (VPN, routed site), and set a login.

## lwIP / ESP-IDF 6.1 limits

- Stateful DHCPv6 (addresses from a DHCPv6 server) is not implemented in lwIP (`dhcp6_enable_stateful` is a stub).
  Only stateless DHCPv6 (DNS) works; addresses come from SLAAC or static config.
- No DHCPv6 prefix delegation, no router advertisement sending, no IPv6 forwarding (bridge mode bridges at L2, so
  clients of the bridged AP get IPv6 from the LAN router directly).
- lwIP has no static IPv6 default route or prefix length; XZG adds them with the lwIP hooks `LWIP_HOOK_IP6_ROUTE` and
  `LWIP_HOOK_ND6_GET_GW` (main/net6.c).
- Up to 5 IPv6 addresses per interface (link-local, ULA, global, static, one more), RDNSS keeps one server.
- DHCPv6 DNS answers overwrite DNS slots from 0 (lwIP behaviour): on dual-stack networks with DHCPv6 the IPv6 servers
  may replace the IPv4 ones, which is fine because they resolve both A and AAAA.
- The ESP32 EMAC receives ff02::1 and the solicited-node / joined groups because the IDF 6.1 Ethernet glue programs the
  MAC filter from lwIP's MLD (all-nodes included); W5500 runs in MACRAW mode. In bridge mode the EMAC is promiscuous.

## For later: Matter and a Thread border router

`main/net6.{c,h}` is the single owner of IPv6 state: per-interface config, address queries, the GOT_IP6 event handling,
multicast join/leave (`net6_join_group`), a small route table (`net6_route_add(prefix, len, netif, via)`) already wired
into the route hooks (for Thread mesh prefixes behind a BR), and the inbound LAN guard. Matter/OpenThread are not built
in. When OpenThread is added, its BR also implements `lwip_hook_dns_external_resolve`; merge it into net6.c.

## Components

| Component | Network use | IPv6 |
|---|---|---|
| xzg_zigbee_coordinator | `zb_tcp.c` TCP transport, `libclient.c` library fetch, `tools/logrecv.py` | fixed in its PR (AF_UNSPEC resolve, `[v6]:port`, dual-stack receiver) |
| xzg_btproxy_esphome | ESPHome API listen port 6053 | fixed in its PR (dual-stack listen) |
| xzg_ir_component | none of its own (uses the firmware's httpd/MQTT) | not applicable |
| espressif/mdns | A + AAAA records | works (AAAA for link-local and static/SLAAC addresses) |
| espressif/mqtt, esp_http_client | resolve via getaddrinfo | work with v6 literals `[addr]` and AAAA names |
| fugo101/wireguard_lwip 2.0.x | IPv4 underlay and tunnel | not possible without changes upstream |
| tools/bridge (migration loader) | HTTPS download once | not applicable: built with `CONFIG_LWIP_IPV6=n` for its size gate; runs on the IPv4 the old firmware had |

## Tests

- Host: `cc -I main -o /tmp/net6_test tools/test/net6_test.c && /tmp/net6_test` (parsing, CIDR, `[v6]:port`).
- Device: from a Mac on the same LAN, `ping6 fe80::...%en0`, `curl -g 'http://[fe80::...%en0]/api?action=1&param=network'`,
  `ping6 -c2 ff02::1%en0` (the gateway must answer: multicast reception). Static ULA: set `fd00:1::10/64`, add
  `fd00:1::2/64` to the Mac (needs sudo) or reach it via the link-local route.
