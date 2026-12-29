# Web interface

The XZG web interface is a single-page app served by the device itself on **port 80** (HTTP). Open the device IP address or hostname in a browser. Pages load inside a common shell: top bar, sidebar navigation and the page content.

Login, IP access lists and other access controls have their own page: [Security & access](security.md).

## Navigation

The sidebar contains:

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

At the bottom of the sidebar you find the dark/light theme switch and the language selector. Pages of a group appear as tabs above the content.

Page URLs: `/` (Status), `/zigbee`, `/ir`, `/general`, `/network`, `/uarts`, `/tools`, `/about`, `/mqtt`, `/vpn`, `/hardware`, `/logs`, `/ble`, `/debug`. The old `/mt` page was removed with the XZG-MT bridge.

!!! note
    The sidebar "Logout" item is normally hidden. To sign out use the **Logout** link on the General page or open `/logout`.

Theme, language and clock format are stored per browser (not on the device).

## Status bar

The top bar shows a clock and a row of icons. An icon is shown only when its feature is active; click it to open the related page, hover for details.

- Ethernet, Wi-Fi, Access point
- MQTT, VPN (WireGuard), Bluetooth
- Zigbee coordinator (state, radio type, channel / PAN, devices, open joining)
- Infrared (learning, sending, error)
- UART 1 / UART 2 bridge (clients, ↑ tx / ↓ rx in kB); hidden for a UART that runs the local coordinator
- Remote logs
- Update available / Updating / Web files outdated
- System warning – temperature ≥ 70 °C or heap usage ≥ 90 %

![Top bar with clock and status icons](assets/images/wiki/status-bar-icons.png)

The **clock** shows the device local time; the tooltip shows the operating time. Click it to switch between 12 h and 24 h format (saved in the browser).

## Dashboard (Status)

![Status page with gateway in the centre, LAN/Wi-Fi/MQTT/UART cards and System card](assets/images/wiki/dashboard.png)

The Status page draws a scene: the gateway in the centre, one line per active connection and one card per line. Click a card to expand its details; several cards can be open at once. The dashboard has no settings of its own – it reflects the device configuration and refreshes live (UART radio info every 10 s, display every second).

Cards appear only for enabled features. An enabled link that is down is drawn dashed and shows "Disconnected" ("No connection" for a UART whose radio does not respond).

| Card | Shown when | Rows |
|------|-----------|------|
| LAN | Ethernet enabled | IPv4, Subnet, Gateway, DNS, MAC, Speed, IPv6, DHCP |
| Wi-Fi | Wi-Fi client enabled | SSID, RSSI, IPv4, Gateway, DNS, MAC, IPv6, DHCP |
| Access point | AP active | SSID, Channel, Security, Clients, IPv4 |
| VPN | WireGuard enabled | Local IP address, Endpoint address |
| MQTT | broker configured | MQTT broker, Connected for, Messages sent / received |
| UART 1 / UART 2 | that UART enabled | USB (when bridged), Role (Z-Stack / EZSP / ZBOSS / RAW / LoRa), Chip model, Firmware, IEEE address, RTT (ms), Socket (clients), Connection time, TX / RX (KB) |
| Bluetooth | Bluetooth mode not *Off* | *Proxy*: API clients, Connections used (x/y), Advert rate (/s); *Read sensors*: devices online |
| Zigbee · UART n / Zigbee · TCP | local coordinator on (it replaces the UART card of its line) | State, Adapter, Coordinator address (TCP), Channel / PAN, Devices, Permit join, RX / TX (KB) |
| System | always | see below |

![Dashboard, System card expanded](assets/images/wiki/dashboard-system-card-expanded.png)

**System card:** progress bars at the top for CPU load, Heap, File system and NV storage, then rows (each shown only when the device reports the value): Device ID (hostname), Hardware (board), Chip (model · cores × MHz), Flash (MB, "int." for internal), PSRAM (MB, only when present), Temperature, 1W Temperature (only with a 1-Wire sensor), Operating time, Firmware, ESP-IDF version, GCC version, Local time, and an "Update available" row when a newer firmware exists. The card turns amber when CPU load > 90 %, temperature > 80 °C or heap usage > 90 %.

## Languages

The interface is available in 14 languages: English, Ukrainian, Chinese, Spanish, Portuguese, Russian, French, German, Japanese, Turkish, Italian, Polish, Czech, Hungarian.

Choose the language in the sidebar or on the login page (flags only on narrow screens). The first visit uses the browser language if supported, otherwise English; the choice is stored in the browser.

!!! note
    English is complete; Russian, Ukrainian and German are mostly translated, the other languages only partially. Missing texts fall back to English.

Want to help? Translations happen on Weblate — see [Translate XZG](translate.md).

## About page

The **About** page shows the project description and links: Official Wiki, Telegram and Discord communities, issue tracker on GitHub, project repository, support options (GitHub Sponsors/profile, PayPal, Buy Me a Coffee) and a link to contact the author. Nothing is configurable there.

![About page with project links and support options](assets/images/wiki/about-page.png)
