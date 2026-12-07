# Bluetooth proxy & MT bridge

This page covers two optional integrations: the **Bluetooth LE proxy** for Home Assistant (experimental) and the **XZG-MT bridge** that lets the XZG-MT tool flash and reset the Zigbee chip through the gateway.

## Bluetooth proxy (experimental)

The gateway can act as an **ESPHome Bluetooth proxy**: it forwards raw BLE advertisements and GATT operations (connect, services, read, write, notify) to Home Assistant.

!!! warning "Experimental"
    The real limit is **free heap**. On a busy board (Ethernet + Wi-Fi + WireGuard + MQTT + 2 UART bridges) enabling BLE left only 1-8 KB of free heap in testing, and the web server and MQTT stopped or the device rebooted. BLE needs roughly 35-45 KB. Use it on boards without WireGuard or Wi-Fi, and prefer Ethernet.

### Requirements

- ESP32 (classic) with BLE 4.2: legacy advertising only, no Coded/2M PHY. It behaves the same on all supported boards, because only the ESP32 itself matters here (it has been tested on several different boards).
- The Bluetooth radio is shared with Wi-Fi, so Ethernet is preferred.

### Enabling

Open the **BT proxy** page (`/bt`) and turn on **Enable the Bluetooth LE advertisement proxy**. It is **off** by default. Saving restarts the device. While it is off, the Bluetooth controller memory (about 100 KB) is released at boot.

<!-- SCREENSHOT: bt-proxy-page.png | BT proxy page with settings and the device table -->
*(screenshot to be added)*

### Who connects

- **Home Assistant** through the ESPHome integration, over the ESPHome Native API on **TCP 6053**. Discovery is automatic through mDNS (`_esphomelib._tcp`, registered only while the proxy is enabled).
- Several API clients may connect at once (see *Max API clients*).
- The device identifies itself with its Ethernet MAC, so its identity in Home Assistant stays stable.
- The IP allow/deny lists apply to this port (row "Bluetooth proxy API (ESPHome)" on the access page).

### Settings

| Setting | Description | Default |
|---|---|---|
| Enable proxy | Turns the proxy on (restart on save) | Off |
| Noise key | Base64 32-byte key; enables encrypted API (Noise_NNpsk0_25519_ChaChaPoly_SHA256). Empty = plaintext API, use only on a trusted LAN | Empty |
| Scan mode | Passive or active scanning (Home Assistant can switch it) | Passive |
| Scan interval | BLE scan interval | 100 |
| Scan window | Scan window, limited to the interval | 50 |
| Max connections | Simultaneous GATT connections | 2 (1-3) |
| Max API clients | Simultaneous Home Assistant connections | 2 (1-4) |
| Min RSSI | Drop advertisements weaker than this | -95 dBm |
| Dedup, ms | Suppress repeated adverts from one device (0-60000) | 1000 |
| Max rate | Maximum advertisements per second (0-1000) | 50 |
| Batch, ms | Batch adverts before sending; 0 = off (0-5000) | 100 |
| Allow list / Deny list | Comma-separated MAC addresses | Empty |

The page also shows live status: advertisement rate, dropped adverts, clients, connections used/max, heap (min, free, largest) and a table of the last 20 devices (MAC, RSSI, age).

### Limits and status

- Scanning works (about 12-18 adverts/s measured). GATT connects work but are not fully reliable: in a 20-connect test 13 succeeded, 6 hit radio errors, 1 timed out.
- Pair, unpair and clear-cache are implemented, but pairing is untested on real peripherals.
- Noise encryption on the board and Home Assistant connect tuning are still open items.

!!! note "Known quirks"
    Some UI hints differ from the code: the connection limit is clamped to 1-3 although the hint says 1-4, and the scan interval unit is not consistent between the hint and the code.

## XZG-MT bridge

The [XZG-MT](https://mt.xyzroe.cc) tool can treat the gateway as a bridge with local serial ports (preset **Local Serial via Bridge**) to flash and reset the Zigbee chip. It is always on; there is no setting for it. Everything is plain HTTP, no TLS.

### Who connects

- The **XZG-MT tool** in your browser, to the bridge on **HTTP port 8765**.
- Your browser to the normal web port, for the **MT** page and the `/mt/*` proxy.

### Bridge API (port 8765)

CORS is enabled and the IP allow/deny lists apply ("WebSocket / XZG-MT endpoints"). Max 4 sockets.

| Endpoint | Purpose |
|---|---|
| `GET /mdns` | Device list: `/dev/uart1` (port 6638) and `/dev/uart2` (port 6639) |
| `/connect` | WebSocket to UART byte pipe |
| `GET /sc?port=6638\|6639[&dtr=0\|1][&rts=0\|1][&baud=N]` | DTR = BSL line, RTS = RESET line (1 = asserted); `baud` sets UART speed; 400 if no parameter |
| `GET /gl[?port=6639]` | Control pins for MT templates (`zb:boot`, `zb:reset`) |
| `GET /gpio?path=rst\|bsl&set=0\|1[&port=6639]` | Set a control pin |

### MT page and proxy (main web port)

The **MT** menu page is an iframe of `/mt/index.html`. `GET /mt/*` streams the files from `http://mt.xyzroe.cc/` (15 s timeout, nothing stored on the device; `502` if the upstream fails). The gateway therefore needs internet access to open the MT UI, while your browser only needs to reach the gateway.

<!-- SCREENSHOT: mt-page.png | MT page showing the XZG-MT tool inside the iframe -->
*(screenshot to be added)*
