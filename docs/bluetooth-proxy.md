# Bluetooth proxy

The gateway can act as an **ESPHome Bluetooth proxy**: it forwards raw BLE advertisements and GATT operations (connect, services, read, write, notify) to Home Assistant.

!!! warning "Experimental"
    The real limit is **free heap**. On a busy board (Ethernet + Wi-Fi + WireGuard + MQTT + 2 UART bridges) enabling BLE left only 1-8 KB of free heap in testing, and the web server and MQTT stopped or the device rebooted. BLE needs roughly 35-45 KB. Use it on boards without WireGuard or Wi-Fi, and prefer Ethernet.

## Requirements

- ESP32 (classic) or ESP32-S3. On the ESP32 classic (BLE 4.2) only legacy advertising works, no Coded/2M PHY; it behaves the same on all boards with that chip (tested on several). On ESP32-S3 boards with PSRAM the BLE host memory is taken from PSRAM, which leaves much more internal heap.
- The Bluetooth radio is shared with Wi-Fi, so Ethernet is preferred.

## Enabling

Open the **BT proxy** page (`/bt`) and turn on **Enable the Bluetooth LE advertisement proxy**. It is **off** by default. Saving restarts the device. While it is off, the Bluetooth controller memory (about 100 KB) is released at boot.

![BT proxy page with live status, device table and settings](assets/images/wiki/bt-proxy-page.png)

## Who connects

- **Home Assistant** through the ESPHome integration, over the ESPHome Native API on **TCP 6053**. Discovery is automatic through mDNS (`_esphomelib._tcp`, registered only while the proxy is enabled).
- Several API clients may connect at once (see *Max API clients*).
- The device identifies itself with its Ethernet MAC, so its identity in Home Assistant stays stable.
- The IP allow/deny lists apply to this port (row "Bluetooth proxy API (ESPHome)" on the access page).

## Settings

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

While the proxy is enabled, the page also shows live status: advertisement rate, dropped adverts, clients, connections used/max, heap (min, free, largest) and a table of the last 20 devices (MAC, RSSI, age).

## Troubleshooting

| Problem | Check |
|---|---|
| Home Assistant does not find the proxy | **Enable** is on and the device was restarted after saving; the browser shows the status card with a live advertisement rate; Home Assistant is on the same network (discovery goes over mDNS, which does not cross networks); the address of Home Assistant is not blocked by the access lists for the *Bluetooth proxy API (ESPHome)* service |
| No advertisements arrive | No BLE devices nearby are sending; **Min RSSI** is not too high; the device is not in the **Deny list** (or is missing in the **Allow list**, when one is set); **Max rate** is not set too low |
| Web server or MQTT stops, device reboots with the proxy on | Not enough free heap: switch off Wi-Fi, WireGuard or the BT proxy itself; watch the heap bars on the dashboard and the status card |
| A device cannot be read over GATT | Known limit: GATT connections work but are not fully reliable; bring the device closer and retry. Noise encryption is not finished either |

## Limits and status

- Scanning works (about 12-18 adverts/s measured). GATT connects work but are not fully reliable: in a 20-connect test 13 succeeded, 6 hit radio errors, 1 timed out.
- Pair, unpair and clear-cache are implemented, but pairing is untested on real peripherals.
- Noise encryption on the board and Home Assistant connect tuning are still open items.

!!! note "Known quirks"
    Some UI hints differ from the code: the connection limit is clamped to 1-3 although the hint says 1-4, and the scan interval unit is not consistent between the hint and the code.
