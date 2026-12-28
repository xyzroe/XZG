# Network

All network settings live on the **Network** page of the Web UI. The device name is set on the **General** page ([General](general.md)); time servers and the time zone are covered on [Time](time.md).

!!! warning
    Saving the Network page **always restarts the device**. The Web UI also refuses to save if neither Ethernet nor Wi-Fi is enabled ("No network interfaces are enabled. Please activate at least one interface to continue.").

![Network page, all cards (Ethernet, NTP, Wi-Fi, Access point)](assets/images/wiki/network-page.png)

## Device ID (name)

The device name (mDNS hostname, DHCP hostname, AP name, MQTT identifiers) is set on the **General** page — see [General](general.md#device-card).

## Startup order

Ethernet starts first (only if it is enabled **and** the board defines an Ethernet PHY), then Wi-Fi, the fallback AP timer, the web server, mDNS and time sync.

Both interfaces can be up at the same time. Ethernet has the higher route priority: the LAN is the default route while the cable is connected, and Wi-Fi takes over when the Ethernet link is lost. IPv6 is link-local only.

## Ethernet

| Setting | Description | Default |
|---|---|---|
| Enable | Turn the Ethernet interface on | on |
| DHCP | Get address and DNS from the DHCP server | on |
| IPv4 | Static address (editable only with DHCP off) | 0.0.0.0 |
| Subnet | Static netmask | 255.255.255.0 |
| Gateway | Static gateway | 0.0.0.0 |
| DNS 1 / DNS 2 | Static DNS servers | 1.1.1.1 / 8.8.8.8 |

The **Ethernet** status card shows Status, Speed (10 or 100 Mbps), DHCP, IPv4, Subnet, Gateway, DNS, MAC and the IPv6 link-local address.

![Network page, Ethernet status card](assets/images/wiki/network-ethernet-status-card.png)

![Network page, Ethernet settings card](assets/images/wiki/network-ethernet-card.png)

!!! note
    The PHY type (LAN8720, IP101, RTL8201, DP83848, KSZ80xx, TLK110 or generic 802.3 on the internal EMAC of the ESP32; W5500 over SPI on the ESP32-S3), its pins, PHY address and RMII clock mode come from the **board configuration**, not from the Network page. On the ESP32 the Ethernet uses the internal MAC (RMII); ESP32-S3 boards use a W5500 chip over SPI. No other SPI Ethernet chip is supported.

## Wi-Fi

![Network page, Wi-Fi settings card](assets/images/wiki/network-wifi-card.png)

| Setting | Description | Default |
|---|---|---|
| Enable | Turn the Wi-Fi client on | off |
| DHCP | Automatic addressing | on |
| SSID | Network name, 2-32 characters | empty |
| Password | 8-64 characters; empty means an open network | empty |
| IPv4 / Subnet / Gateway / DNS 1 / DNS 2 | Static settings, used only with DHCP off | 0.0.0.0 / 255.255.255.0 / 0.0.0.0 / 1.1.1.1 / 8.8.8.8 |

- The Wi-Fi client is active only if Wi-Fi is enabled **and** the SSID is not empty. Otherwise the Wi-Fi driver is not started, which saves about 36 KB of heap.
- Use **Scan for Wi-Fi networks** to pick a network (table: SSID, Security, Channel, RSSI; up to 20 entries; "WiFi networks not found" if empty) or **Enter manually**. A scan briefly interrupts a connection attempt that is in progress.
- The device reconnects automatically after a disconnect.

![Wi-Fi card after a scan: list of networks](assets/images/wiki/network-wifi-scan.png)
- The ESP32 radio is 2.4 GHz.
- A "Mode" selector (11B/11G/11N/LR) is visible on the page, but it has no effect in this firmware; ignore it.

The **Wi-Fi** status card shows Status, Mode, SSID, DHCP, IPv4, Subnet, Gateway, DNS, an RSSI bar, MAC and IPv6.

!!! note
    WPA3-Personal (SAE) and WPA2/WPA3 transition networks are supported: WPA3/SAE is compiled in, and with a password set the client accepts any personal auth mode from WPA-PSK upward. Enterprise (802.1X) networks are not supported.

## Fallback access point and captive portal

The **Access point** card controls the device's own Wi-Fi network.

| Setting | Description | Default |
|---|---|---|
| Mode | `Fallback only (no network)`, `Always on, own network`, `Always on, bridged to Ethernet` | Fallback only |
| Channel | 1-13 (invalid value becomes 1) | 1 |
| Network name | Empty = device ID, max 32 characters | empty |
| Password | 8-63 characters, WPA2-PSK; empty = open | empty |

!!! warning
    A password shorter than 8 characters is stored as empty, so the access point becomes **open**.

Up to 4 clients can connect.

### Modes

- **Fallback only:** the AP starts only if neither Ethernet nor Wi-Fi has been connected for 60 seconds, after boot or after any link loss. Once started, it appears to stay up until the next reboot.
- **Always on, own network:** the AP runs together with the Wi-Fi client. The device address on it is `192.168.4.1`.
- **Always on, bridged to Ethernet:** Ethernet and the AP are bridged; the bridge takes the IP (DHCP or the Ethernet static IP) and AP clients get addresses from your LAN router. Requires working Ethernet, otherwise a standalone AP is used.

The **Access point** status card shows Mode, SSID, Channel, Security, Clients and IPv4.

### Captive portal

On a standalone AP (not bridged) the device runs a small captive portal: DHCP announces `http://192.168.4.1/`, a tiny DNS server answers every name with `192.168.4.1`, and the usual OS connectivity-check URLs (for example `/generate_204`, `/hotspot-detect.html`, `/connecttest.txt`) redirect to the Web UI. Your phone will normally offer "Sign in to network" and open the Web UI directly. These probe URLs need no login.

To set up a new device: connect to the AP named after the device ID (default `XZG-XXXX`), open `http://192.168.4.1/` if the sign-in page does not appear, then configure Ethernet or Wi-Fi.

## Static IP and DNS

Ethernet and Wi-Fi are configured independently. To use a static address, switch **DHCP** off and fill in IPv4, Subnet, Gateway, DNS 1 and DNS 2. With DHCP on, DNS comes from the DHCP server. Only IP parsing is checked; make sure the values are consistent yourself.

## IPv6

XZG speaks IPv6 on Ethernet (ESP32 EMAC and W5500), the Wi-Fi client, the Ethernet+AP bridge and — link-local only — on its own access point. IPv4 and IPv6 run side by side, and IPv6-only networks work too: nothing waits for an IPv4 lease.

### Settings

| Setting | Default | Meaning |
|---|---|---|
| Enable IPv6 | on | Off = no IPv6 at all, not even link-local |
| Only local IPv6 clients | on | Refuses connections from global IPv6 addresses outside the device's own prefixes (see [Security & access](security.md#ip-access-lists)) |
| IPv6 mode (per interface) | Automatic | Automatic = SLAAC from router advertisements, DNS from RDNSS and stateless DHCPv6. Static = address/prefix, gateway, DNS below. Link-local only = `fe80::` only |
| Address/prefix | — | e.g. `2001:db8::10/64` or `fd00:1::10/64`; prefix defaults to /64 |
| Gateway | — | usually the router's link-local address, e.g. `fe80::1` |
| DNS | — | IPv6 DNS server; goes into the last DNS slot, IPv4 DNS 1/2 keep theirs |

Static IPv4 can be turned off by setting **DHCP** off and the IPv4 address to `0.0.0.0`: the interface then runs IPv6 only.

The Network page shows every address with its state (`dad` = duplicate address detection running, `old` = deprecated), the routers learned from advertisements (or the static gateway) and the DNS servers in use. The same data is in `GET /api?action=0&page=2` (Network page data) as `ip6`, and the MQTT state carries the address as `ip6`. The DNS fields of the Ethernet and Wi-Fi status cards show IPv6 servers as IPv6 too (for example `fe80::1` learned from RDNSS).

All keys live in the `network-config` NVS JSON; missing keys mean the defaults above, so updating from an older version needs no migration, and backups from older versions restore cleanly.

### What uses IPv6

- **Web UI, API, SSE, WebSocket, file manager, OTA upload** — the HTTP server listens dual-stack. Open `http://[address]/`. Link-local works from a computer on the same LAN: `http://[fe80::...%en0]/` (the zone is the computer's interface; some browsers do not accept zones — use curl, or the ULA/global address).
- **Serial bridge TCP ports** (Zigbee socket) — one dual-stack socket per port.
- **mDNS** — AAAA records for every interface's addresses (`xzg.local` resolves to IPv6 too).
- **DNS** — RDNSS (one server) and stateless DHCPv6; on an IPv6-only network names resolve AAAA first.
- **NTP** — servers may be IPv6 literals or names; SNTP restarts when a routable IPv6 address arrives.
- **MQTT broker** — name or IPv6 literal (`2001:db8::5`; the URI gets the brackets); reconnects on new IPv6 addresses.
- **Firmware update check/download** — IPv6 works when the update server has AAAA records. GitHub release downloads do not have them today, so on IPv6-only networks without NAT64 the update check fails.
- **Network log targets** (UDP/TCP syslog, HTTP) — IPv6 literals, `[v6]` in URLs, AAAA names, `.local` via mDNS AAAA.
- **Access lists** accept IPv6 entries (see [Security & access](security.md#ip-access-lists)).

### Not over IPv6

- **WireGuard** — the tunnel underlay and tunnel addresses are IPv4 only, so the tunnel waits for IPv4.
- **Captive-portal DNS on the own AP** — the AP gives IPv4 by DHCP; IPv6 there is link-local only.

### Limits

- **No stateful DHCPv6** — only stateless DHCPv6 (DNS) works; addresses come from SLAAC or static config.
- **No DHCPv6 prefix delegation, no router advertisement sending, no IPv6 forwarding** — bridge mode bridges at L2, so clients of the bridged AP get IPv6 from the LAN router directly.
- **Up to 5 IPv6 addresses per interface** (link-local, ULA, global, static, one more); RDNSS keeps one server.
- **DHCPv6 DNS overwrites the DNS slots** — on dual-stack networks with DHCPv6 the IPv6 servers may replace the IPv4 ones, which is fine because they resolve both A and AAAA.

## Time sync (NTP)

The **NTP** card on the Network page holds the two NTP servers and the *Get NTP server from DHCP* switch; the time zone lives on the General page. How time works — and what breaks without it — is described on [Time](time.md).

## mDNS

mDNS is always on and cannot be disabled. The device is reachable as `http://<device-id>.local`. It advertises:

- `_http._tcp` on port 80;
- `_xzg._tcp` on port 6638 with TXT records `board`, `serial_number` (the device ID) and `version`;
- the Bluetooth proxy service, when present.

See also [Lifehacks](lifehacks.md) for Zigbee2MQTT autodiscovery via `mdns://`.

## Troubleshooting

| Symptom | What to check |
|---|---|
| Cannot find the device | Open `http://<device-id>.local`, or look at your router's DHCP list. Some networks block mDNS. |
| Ethernet shows no link / "init failed" in the log | Wrong or missing PHY settings in the board configuration; check the cable and the board profile. |
| Wi-Fi does not connect | Check that Wi-Fi is enabled and the SSID is filled; 2.4 GHz only; password 8+ characters. Try the scan list. |
| Own AP `XZG-XXXX` appeared | No link for 60 s in fallback mode. Connect to it, open `http://192.168.4.1/` and fix the settings. |
| AP has no password | A password under 8 characters is stored as empty; set 8+ characters. |
| Cannot save the Network page | Enable at least one interface. |
| Wrong time | See [Time](time.md) |
| Changed settings, device went offline | Saving restarts the device; wait and reconnect, possibly on the new IP. |
