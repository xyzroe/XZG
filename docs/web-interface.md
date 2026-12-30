# Web interface

Open the device IP or `http://<device-id>.local` in a browser (HTTP, port 80). Login and access lists: [Security & access](security.md).

## Navigation

| Item | Tabs on the page |
|------|------------------|
| Status | – (dashboard) |
| Zigbee | – (local Zigbee coordinator: Devices, Map, Groups, Settings tabs inside the page) |
| Bluetooth | – (mode and settings; in *Read sensors* also the Nearby and Devices lists) |
| IR | – (Infrared: Devices, Codes, Receiver, Settings tabs) |
| UARTs | – (UART cards with the Radio firmware card) |
| Network | Network, VPN |
| Integrations (MQTT) | – (MQTT) |
| Settings (General) | General, Hardware |
| Tools | System, Logs, Debug |
| About | – |

The theme switch is at the bottom of the sidebar; theme and clock format are stored in the browser, not on the device. The interface language is a device setting: [Languages](#languages).

Page URLs: `/` (Status), `/zigbee`, `/ir`, `/general`, `/network`, `/uarts`, `/tools`, `/about`, `/mqtt`, `/vpn`, `/hardware`, `/logs`, `/ble`, `/debug`.

To sign out, use **Logout** on the General page or open `/logout`.

## Status bar

Icons appear only for active features; click to open the page, hover for details.

- Ethernet, Wi-Fi, Access point
- MQTT, VPN (WireGuard), Bluetooth
- Zigbee coordinator (state, radio type, channel / PAN, devices, open joining)
- Infrared (learning, sending, error)
- UART 1 / UART 2 bridge (clients, ↑ tx / ↓ rx in kB); hidden for a UART that runs the local coordinator
- Remote logs
- Update available / Updating / Web files outdated
- System warning – temperature ≥ 70 °C or heap usage ≥ 90 %

![Top bar with clock and status icons](assets/images/wiki/status-bar-icons.png)

The **clock** shows device time (tooltip: uptime); click to switch 12 h / 24 h.

## Dashboard (Status)

![Status page with gateway in the centre, LAN/Wi-Fi/MQTT/UART cards and System card](assets/images/wiki/dashboard.png)

One card per active connection; click a card to expand it. Updates live (UART radio info every 10 s). An enabled link that is down is dashed and shows "Disconnected" ("No connection" for a UART whose radio does not respond).

| Card | Shown when | Rows |
|------|-----------|------|
| LAN | Ethernet enabled | IPv4, Subnet, Gateway, DNS, MAC, Speed, IPv6, DHCP |
| Wi-Fi | Wi-Fi client enabled | SSID, RSSI, IPv4, Gateway, DNS, MAC, IPv6, DHCP |
| Access point | AP active | SSID, Channel, Security, Clients, IPv4 |
| VPN | WireGuard enabled | Local IP address, Endpoint address |
| MQTT | broker configured | MQTT broker, Connected for, Messages sent / received |
| UART 1 / UART 2 | that UART enabled | USB (when bridged), Role (Z-Stack / EZSP / ZBOSS / RAW), Chip model, Firmware, IEEE address, RTT (ms), Socket (clients), Connection time, TX / RX (KB) |
| Bluetooth | Bluetooth mode not *Off* | *Proxy*: API clients, Connections used (x/y), Advert rate (/s); *Read sensors*: devices online |
| Zigbee · UART n / Zigbee · TCP | local coordinator on (it replaces the UART card of its line) | State, Adapter, Coordinator address (TCP), Channel / PAN, Devices, Permit join, RX / TX (KB) |
| System | always | see below |

![Dashboard, System card expanded](assets/images/wiki/dashboard-system-card-expanded.png)

**System card:** CPU, heap, file system and NVS usage bars; device ID, board, chip, flash, PSRAM, temperature, uptime, firmware and ESP-IDF versions, local time, and "Update available" when there is one. It turns amber at CPU load > 90 %, temperature > 80 °C or heap usage > 90 %.

## Languages

The interface is available in 14 languages: English, Ukrainian, Chinese, Spanish, Portuguese, Russian, French, German, Japanese, Turkish, Italian, Polish, Czech, Hungarian.

The language is a device setting: **Settings → General → Interface language**. It is the same for every browser. The gateway downloads the translation file from GitHub (through the [GitHub mirror](general.md#github-mirror) if one is set), so it needs internet access; until the download finishes, or if it fails, the page shows English and a short notice. Choosing English again also downloads the English file. The gateway keeps one language file at a time. All 14 languages are complete; part of the texts is machine-translated and awaits review ([Translate XZG](translate.md)).

!!! note "After updating to 20261230"
    The old per-browser language choice is no longer used. After the update every browser shows English until you choose the language once in **Settings → General**.

## About page

Project links (wiki, Telegram, Discord, GitHub issues and repository) and support options.

![About page with project links and support options](assets/images/wiki/about-page.png)
