# Network

Network settings are on the **Network** page. The device name is set on [General](general.md#device-card); the time zone and NTP behaviour are on [Time](time.md).

!!! warning
    Saving the Network page **always restarts the device**. At least one of Ethernet or Wi-Fi must be enabled, otherwise saving is refused.

![Network page, all cards (Ethernet, NTP, Wi-Fi, Access point)](assets/images/wiki/network-page.png)

## Startup order

Ethernet starts first (if enabled and the board has an Ethernet PHY), then Wi-Fi, the fallback AP timer, the web server, mDNS and time sync.

Ethernet and Wi-Fi can be up together. Ethernet is the default route while the cable is connected; Wi-Fi takes over when the link is lost.

## Ethernet

| Setting | Description | Default |
|---|---|---|
| Enable | Ethernet interface on | on |
| DHCP | Address and DNS from DHCP | on |
| IPv4 / Subnet / Gateway | Static settings (DHCP off) | 0.0.0.0 / 255.255.255.0 / 0.0.0.0 |
| DNS 1 / DNS 2 | Static DNS servers | 1.1.1.1 / 8.8.8.8 |

The status card shows link state, speed (10/100 Mbps), addresses, MAC and IPv6.

![Network page, Ethernet status card](assets/images/wiki/network-ethernet-status-card.png)

![Network page, Ethernet settings card](assets/images/wiki/network-ethernet-card.png)

!!! note
    The PHY type, pins, PHY address and RMII clock come from the **board configuration** ([Supported hardware](hardware.md)), not from this page. ESP32: internal EMAC with LAN8720, IP101, RTL8201, DP83848, KSZ80xx, TLK110 or generic 802.3 PHY. ESP32-S3: W5500 over SPI only.

## Wi-Fi

![Network page, Wi-Fi settings card](assets/images/wiki/network-wifi-card.png)

| Setting | Description | Default |
|---|---|---|
| Enable | Wi-Fi client on | off |
| DHCP | Automatic addressing | on |
| SSID | 2-32 characters | empty |
| Password | 8-64 characters; empty = open network | empty |
| IPv4 / Subnet / Gateway / DNS 1 / DNS 2 | Static settings (DHCP off) | 0.0.0.0 / 255.255.255.0 / 0.0.0.0 / 1.1.1.1 / 8.8.8.8 |

- The client runs only if Wi-Fi is enabled **and** the SSID is set; otherwise the Wi-Fi driver is not started (saves about 36 KB of heap).
- **Scan for Wi-Fi networks** lists up to 20 networks; or use **Enter manually**. A scan briefly interrupts a connection attempt.
- 2.4 GHz only. Personal networks from WPA-PSK up to WPA3 (SAE, also WPA2/WPA3 transition mode) work; Enterprise (802.1X) does not.
- The device reconnects automatically.
- The "Mode" selector (11B/11G/11N/LR) has no effect; ignore it.

![Wi-Fi card after a scan: list of networks](assets/images/wiki/network-wifi-scan.png)

## Fallback access point and captive portal

| Setting | Description | Default |
|---|---|---|
| Mode | `Fallback only (no network)`, `Always on, own network`, `Always on, bridged to Ethernet` | Fallback only |
| Channel | 1-13 | 1 |
| Network name | Empty = device ID; max 32 characters | empty |
| Password | 8-63 characters, WPA2-PSK; empty = open | empty |

!!! warning
    A password shorter than 8 characters is stored as empty: the access point becomes **open**.

Up to 4 clients.

### Modes

- **Fallback only:** the AP starts when neither Ethernet nor Wi-Fi has been connected for 60 s (after boot or a link loss). It switches off again once the network is back and no client is connected to it.
- **Always on, own network:** AP alongside the Wi-Fi client; device address `192.168.4.1`.
- **Always on, bridged to Ethernet:** Ethernet and AP are bridged; the bridge takes the device IP (DHCP or the Ethernet static IP) and AP clients get addresses from your LAN router. Without working Ethernet a standalone AP is used.

### Captive portal

On a standalone (not bridged) AP, every DNS name resolves to `192.168.4.1` and OS connectivity checks redirect to the Web UI, so phones usually offer "Sign in to network". These probe URLs need no login.

New device: connect to the AP named after the device ID (default `XZG-XXXX`), open `http://192.168.4.1/` if no sign-in page appears, then configure Ethernet or Wi-Fi.

## Static IP and DNS

Ethernet and Wi-Fi are configured separately: switch **DHCP** off and fill in IPv4, Subnet, Gateway and DNS. Only the IP format is checked, not consistency.

## IPv6

IPv6 works on Ethernet, the Wi-Fi client and the Ethernet+AP bridge; on the own AP it is link-local only. IPv4 and IPv6 run side by side; IPv6-only networks work too.

### Settings

| Setting | Default | Meaning |
|---|---|---|
| Enable IPv6 | on | Off = no IPv6 at all, not even link-local |
| Only local IPv6 clients | on | Refuses global IPv6 clients outside the device's own prefixes (see [Security & access](security.md#ip-access-lists)) |
| IPv6 mode (per interface) | Automatic | Automatic = SLAAC, DNS from RDNSS and stateless DHCPv6. Static = fields below. Link-local only = `fe80::` only |
| Address/prefix | — | e.g. `2001:db8::10/64`; prefix defaults to /64 |
| Gateway | — | usually the router's link-local address, e.g. `fe80::1` |
| DNS | — | goes into the last DNS slot; IPv4 DNS 1/2 are kept |

IPv6 only on an interface: DHCP off and IPv4 address `0.0.0.0`.

The Network page lists every address with its state (`dad` = duplicate check running, `old` = deprecated), routers and DNS servers; the DNS fields of the Ethernet and Wi-Fi status cards show IPv6 servers too. The same data is `ip6` in `GET /api?action=0&page=2` and in the MQTT state.

### What uses IPv6

- **Web UI, API, OTA, file manager** — open `http://[address]/`. Link-local: `http://[fe80::...%en0]/` (zone = your computer's interface; some browsers reject zones — use curl or a ULA/global address).
- **Serial bridge TCP ports**.
- **mDNS** — AAAA records (`xzg.local` resolves to IPv6 too).
- **NTP**, **MQTT broker** and **network log targets** — IPv6 literals or AAAA names. Time sync restarts and MQTT reconnects when a new routable IPv6 address arrives.
- **Firmware update check** — only if the server has AAAA records. GitHub downloads do not, so on IPv6-only networks without NAT64 the update check fails.
- **Access lists** accept IPv6 entries.

### Not over IPv6

- **WireGuard** — IPv4 only; the tunnel waits for IPv4.
- **Captive portal on the own AP** — IPv4 by DHCP; IPv6 link-local only.

### Limits

- No stateful DHCPv6 (addresses via SLAAC or static), no prefix delegation, no router advertisements, no IPv6 forwarding. Bridged AP clients get IPv6 from the LAN router.
- Up to 5 IPv6 addresses per interface; one RDNSS server.
- DHCPv6 DNS may replace the IPv4 DNS servers; they resolve both A and AAAA.

## Time sync (NTP)

The **NTP** card holds two NTP servers and *Get NTP server from DHCP*. See [Time](time.md).

## mDNS

Always on. The device is reachable as `http://<device-id>.local` and advertises:

- `_http._tcp` on port 80;
- `_xzg._tcp` on port 6638 with TXT `board`, `serial_number` (device ID), `version`;
- the Bluetooth proxy service, when enabled.

Zigbee2MQTT can find the gateway via `mdns://` — see [Lifehacks](lifehacks.md).

## Troubleshooting

| Symptom | What to check |
|---|---|
| Cannot find the device | `http://<device-id>.local` or your router's DHCP list; some networks block mDNS. |
| Ethernet: no link / "init failed" in the log | Cable and the board profile's PHY settings. |
| Wi-Fi does not connect | Enabled, SSID set, 2.4 GHz, password 8+ characters. |
| AP `XZG-XXXX` appeared | No link for 60 s. Connect to it, open `http://192.168.4.1/`, fix the settings. |
| AP has no password | Set 8+ characters. |
| Wrong time | See [Time](time.md) |
| Device offline after saving | It restarts; reconnect, possibly on a new IP. |
