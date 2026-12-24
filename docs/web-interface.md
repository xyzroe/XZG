# Web interface

The XZG web interface is a single-page app served by the device itself on **port 80** (HTTP). Open the device IP address or hostname in a browser. Pages load inside a common shell: top bar, sidebar navigation and the page content.

## Navigation

The sidebar contains:

| Item | Tabs on the page |
|------|------------------|
| Status | – (dashboard) |
| Zigbee | – (local Zigbee coordinator: Devices, Map, Groups, Settings tabs inside the page) |
| UARTs | UARTs, MT |
| Network | Network, VPN |
| Integrations (MQTT) | MQTT, BT proxy |
| Settings (General) | General, Hardware |
| Tools | System, Logs, Debug |
| About | – |

At the bottom of the sidebar you find the dark/light theme switch and the language selector. Pages of a group appear as tabs above the content.

Page URLs: `/` (Status), `/zigbee`, `/general`, `/network`, `/uarts`, `/tools`, `/about`, `/mqtt`, `/vpn`, `/hardware`, `/logs`, `/mt`, `/bt`, `/debug`.

!!! note
    The sidebar "Logout" item is normally hidden. To sign out use the **Logout** link on the General page or open `/logout`.

Theme, language and clock format are stored per browser (not on the device).

## Status bar

The top bar shows a clock and a row of icons. An icon is shown only when its feature is active; click it to open the related page, hover for details.

- Ethernet, Wi-Fi, Access point
- MQTT, VPN (WireGuard), BT proxy
- Zigbee coordinator (state, radio type, channel / PAN, devices, open joining)
- UART 1 / UART 2 bridge (clients, ↑ tx / ↓ rx in kB); hidden for a UART that runs the local coordinator
- Remote logs
- Update available / Updating / Web files outdated
- System warning – temperature ≥ 70 °C or heap usage ≥ 90 %

![Top bar with clock and status icons](assets/images/wiki/status-bar-icons.png){ data-title="Top bar with clock and status icons" }

The **clock** shows the device local time; the tooltip shows the operating time. Click it to switch between 12 h and 24 h format (saved in the browser).

## Dashboard (Status)

![Status page with gateway in the centre, LAN/Wi-Fi/MQTT/UART cards and System card](assets/images/wiki/dashboard.png){ data-title="Status page with gateway in the centre, LAN/Wi-Fi/MQTT/UART cards and System card" }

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
| Bluetooth | BLE on | API clients, Connections used (x/y), Advert rate (/s) |
| Zigbee · UART n / Zigbee · TCP | local coordinator on (it replaces the UART card of its line) | State, Adapter, Coordinator address (TCP), Channel / PAN, Devices, Permit join, RX / TX (KB) |
| System | always | see below |

![Dashboard, System card expanded](assets/images/wiki/dashboard-system-card-expanded.png){ data-title="Dashboard, System card expanded" }

**System card:** progress bars at the top for CPU load, Heap, File system and NV storage, then rows (each shown only when the device reports the value): Device ID (hostname), Hardware (board), Chip (model · cores × MHz), Flash (MB, "int." for internal), PSRAM (MB, only when present), Temperature, 1W Temperature (only with a 1-Wire sensor), Operating time, Firmware, ESP-IDF version, GCC version, Local time, and an "Update available" row when a newer firmware exists. The card turns amber when CPU load > 90 %, temperature > 80 °C or heap usage > 90 %.

## Login / authentication

By default the web interface is **open** (login disabled, user `admin`, no password). With login enabled, opening any page redirects to the sign-in form:

![Sign-in page](assets/images/wiki/login-page.png){ data-title="Sign-in page" }

### Enable login

1. Open **General** → card **Web login**.
2. Enable **Require login for the web interface**.
3. Enter **Username** (max 32 characters) and **New password** (4–32 characters; empty = keep the current one).
4. Save.

| Setting | Description | Default |
|---------|-------------|---------|
| Require login for the web interface | Turns authentication on | Off |
| Username | Login name, max 32 characters | `admin` |
| New password | 4–32 characters, empty keeps the stored one | none |

Limits and rules:

- A password must be set before login can be enabled ("Set a password before enabling the login"); length outside 4–32 is rejected.
- The password is stored salted and hashed (SHA-256) and is never sent back to the browser.
- **Saving signs all sessions out.**

### How it works

- Browser: sign-in page with username and password ("Sign in"). On success a session cookie is set (`HttpOnly`, `SameSite=Strict`, valid until the browser session ends).
- Scripts: HTTP Basic authentication works as well, e.g. `curl -u user:pass http://<ip>/api?...`.
- Up to **4 sessions** at a time, kept in RAM only – they are lost on reboot. A fifth login replaces the oldest session.
- A wrong password is answered after a 1 s delay and shows "Wrong credentials".
- Without a valid login, API requests return `401 Unauthorized`; the page shell itself loads and redirects to `/login`.
- `/logout` ends the session.

!!! note
    The page files are public; only the API and device functions require login.

## IP access lists

A simple firewall in **General** → card **IP access lists**. Rules are IPv4 addresses or CIDR ranges.

![General page, Web login and IP access lists cards](assets/images/wiki/general-security.png){ data-title="General page, Web login and IP access lists cards" }

| Setting | Description | Default |
|---------|-------------|---------|
| Enable access lists | Master switch | Off |
| Whitelist | Only these addresses may connect; empty = everybody | empty |
| Blacklist | Always blocked | empty |
| Applies to services | Which services the lists affect | Web only |

Rule syntax: `a.b.c.d` or `a.b.c.d/0-32`, separated by space, comma, semicolon or new line; max 16 entries per list (about 255 characters). Example: `192.168.1.0/24, 10.0.0.5`.

**Evaluation**

- **Deny wins:** an address in the blacklist is blocked even if it is also in the whitelist.
- A non-empty whitelist blocks every other address.
- Rules apply only to the ticked services:

| Service | Covers |
|---------|--------|
| Web interface, API, OTA | web UI, API, OTA, file manager, logs |
| TCP serial bridge ports | UART socket bridge connections |
| WebSocket / XZG-MT endpoints | `/connect`, `/mdns`, `/sc`, `/gl`, `/gpio`, `/mt/*` |
| Bluetooth proxy API (ESPHome) | BT proxy API socket |

- Blocked web requests get `403 Forbidden`; blocked TCP connections are dropped and logged.
- IPv6: native IPv6 clients are blocked only by a non-empty whitelist. IPv4-mapped addresses (`::ffff:a.b.c.d`) are matched against the IPv4 rules.
- For WebSocket only the initial handshake is checked.

**Lockout protection:** saving is refused ("These lists would block your own address for the web interface") if the new rules would block the browser you are saving from. Saving also signs out all sessions. If you still lock yourself out from another address, you need physical or other-network access to the device.

## Languages

The interface is available in 14 languages: English, Ukrainian, Chinese, Spanish, Portuguese, Russian, French, German, Japanese, Turkish, Italian, Polish, Czech, Hungarian.

Choose the language in the sidebar or on the login page (flags only on narrow screens). The first visit uses the browser language if supported, otherwise English; the choice is stored in the browser.

!!! note
    English is complete; Russian, Ukrainian and German are mostly translated, the other languages only partially. Missing texts fall back to English.

## About page

The **About** page shows the project description and links: Official Wiki, Telegram and Discord communities, issue tracker on GitHub, project repository, support options (GitHub Sponsors/profile, PayPal, Buy Me a Coffee) and a link to contact the author. Nothing is configurable there.

![About page with project links and support options](assets/images/wiki/about-page.png){ data-title="About page with project links and support options" }

