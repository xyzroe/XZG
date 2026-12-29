# Bluetooth

The Bluetooth radio has three modes:

| Mode | What it does |
|---|---|
| **Off** (default) | Bluetooth off; its controller memory (about 100 KB) is released at boot |
| **Proxy** | Everything the gateway hears goes to Home Assistant, which decodes it ([ESPHome Bluetooth proxy](https://esphome.io/components/bluetooth_proxy.html), port 6053). Connections to devices are possible |
| **Read sensors** | The gateway decodes sensors, buttons, scales and beacons itself and publishes them over MQTT (with Home Assistant and HOMEd discovery). Listen only, never connects |

The mode is set on the **Bluetooth** page; the gateway restarts after saving.

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<id>` = address of the device in lower case without colons (e.g. `a4c138010203`).

## Proxy

Forwards raw BLE advertisements and GATT operations (connect, services, read, write, notify) to Home Assistant.

### Requirements

- ESP32 (classic) or ESP32-S3. ESP32 classic (BLE 4.2): legacy advertising only, no Coded/2M PHY. ESP32-S3 with PSRAM keeps the BLE host in PSRAM, leaving much more internal heap.
- Bluetooth shares the radio with Wi-Fi: prefer Ethernet.

### Who connects

- **Home Assistant** (ESPHome integration) over the Native API on **TCP 6053**, discovered via mDNS (`_esphomelib._tcp`, only while the proxy is on). Several clients may connect.
- The device identifies itself with its Ethernet MAC, so it stays the same device in Home Assistant.
- The IP access lists apply (service "Bluetooth proxy API (ESPHome)").

### Settings

| Setting | Description | Default |
|---|---|---|
| Noise key | Base64 32-byte key; enables encrypted API (Noise_NNpsk0_25519_ChaChaPoly_SHA256). Empty = plaintext API, use only on a trusted LAN | Empty |
| Scan mode | Passive or active scanning (Home Assistant can switch it) | Passive |
| Scan interval | BLE scan interval (the UI hint and the firmware disagree on the unit) | 100 |
| Scan window | Limited to the interval | 50 |
| Max connections | Simultaneous GATT connections | 2 (1-3) |
| Max API clients | Simultaneous Home Assistant connections | 2 (1-4) |
| Min RSSI | Drop advertisements weaker than this | -95 dBm |
| Dedup, ms | Suppress repeated adverts from one device (0-60000) | 1000 |
| Max rate | Maximum advertisements per second (0-1000) | 50 |
| Batch, ms | Batch adverts before sending; 0 = off (0-5000) | 100 |
| Allow list / Deny list | Comma-separated MAC addresses | Empty |

While the proxy is on, the page shows live status: advert rate, drops, clients, connections, heap and the last 20 devices.

### Limits

- Scanning works (about 12-18 adverts/s measured).
- GATT connections are not fully reliable (13 of 20 in a test).
- Pairing is untested on real devices; Noise encryption is not finished.
- Max connections is clamped to 1-3 although the UI hint says 1-4.

## Read sensors

### Formats

BTHome v1 and v2, Xiaomi MiBeacon, ATC1441 and pvvx, Mi scales 1 and 2, iBeacon, Eddystone, iTAG, standard services (temperature, humidity, battery), Espruino. Any other device with a fixed address can be added for presence. Details and models: [BLE_PROTOCOLS.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_PROTOCOLS.md).

> Tested with published examples and an over-the-air simulator, **not with real sensors**.

### Devices

![Bluetooth page in the mode Read sensors, tab Devices: a card per added device](assets/images/wiki/ble-page.png)

- **Nearby** lists devices not yet added while the tab is open. Many sensors send rarely: press the remote's button or open the door. *Add by address* adds a device not in the list.
- **Devices**: one card per added device (name, on/off, key, scale body data, delete). Only added devices are published, at most 32.

### Pictures

Cards of known models show a picture. The browser loads it from GitHub (it needs internet, the gateway itself downloads nothing). Switch: tab *Settings*, on by default.

**No picture for your device?** [See the list of devices and pictures](https://github.com/xyzroe/xzg_ble_component/tree/images#devices). To add one:

1. Take a picture with a transparent background and make it a 400 x 400 PNG, the device centred, about 368 px on its longer side.
2. Name it as the model shown on the card, with `-` instead of spaces: `Mi-Scale.png`.
3. Send a pull request to the [`images` branch](https://github.com/xyzroe/xzg_ble_component/tree/images#add-a-picture): the file goes to `devices/`, and update the line in the list.

No firmware update is needed.

### Key

Encrypted devices need their key ("bindkey", 32 hex digits, 24 for old Xiaomi devices). It is created when pairing with the vendor app and cannot be read over the air.

### Scale

Body fat needs a Mi scale 2 and the height, year of birth and sex of one person. It is an estimate and differs from the Mi app.

### Settings

| Key | Default | Meaning |
|---|---|---|
| `bleRole` | 0 | 0 off, 1 proxy, 2 read sensors |
| `bleScanInt`, `bleScanWin` | 100, 50 | How often and how long a scan listens, ms. Equal values = always |
| `bleRssiMin` | -95 | Weaker devices are ignored, dBm |
| `bleAvail` | 30 | Minutes without a packet until a device is offline (beacons: away) |
| `blePubInt` | 10 | Shortest time between two messages of a device, s. Buttons, doors and motion are sent at once |

Other `ble...` keys belong to the proxy.

## MQTT

| Topic | Content |
|---|---|
| `<topic>/ble/<id>/state` | Retained JSON with all values: `{"rssi":-67,"temperature":21.4,"door":false}`; `null` = not received since the start |
| `<topic>/ble/<id>/event/<key>` | A button or dimmer: `{"event_type":"press"}`; `<key>` = `button`, `button_2`, `dimmer` … |
| `<topic>/ble/<id>/avail` | Retained `online` / `offline` |

There are no MQTT commands. Devices are managed on the web page or over HTTP: `GET /api/ble/status`, `/devices`, `/nearby`, `POST /api/ble/add`, `/set`, `/delete`. All formats and errors: [BLE_INTERFACES.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_INTERFACES.md). The web login applies.

**Home Assistant** and **HOMEd** discovery follow the MQTT page switches. Each Bluetooth device becomes its own device: sensors, binary sensors, `event` entities for buttons, `presence` for beacons. HOMEd shows a button as `action` and needs its Custom service 2.2.0 or newer.

- Renaming keeps topics, entities and history. HOMEd keeps the first name.
- Deleting removes the device from both. In the modes *Off* and *Proxy* the devices stay, but are `offline`.
- HOMEd does not notice when the gateway itself goes offline.

## Storage and backup

Devices are stored in `/persist/ble/devices.json`; they survive updates, not a clean `-full.bin` install. The backup on the Tools page contains them **with their keys in plain text**: keep the file private.

## Memory and size

Bluetooth starts only with 40000 bytes of free internal memory. From one minute after start it stops when less than 10 KB free, or no 6 KB block, lasts 10 s; it then stays off until restart (the page says so; devices can still be edited).

Free internal memory while pages load, now / lowest since the start (component v0.3.0):

| | Off | Proxy, Home Assistant connected | Read sensors, no devices |
|---|---|---|---|
| T-ETH-Lite with PSRAM: Ethernet, Zigbee, MQTT, IR | 132 / 116 KB | 69 / 55 KB | 66 / 51 KB |
| The same with PSRAM switched off | 118 / 77 KB | 33 / 4 KB | 42 / 3 KB |

The lowest value without PSRAM is a short moment during start. With 32 devices (16 encrypted), 35 KB stayed free.

## Troubleshooting

| Problem | Check |
|---|---|
| Home Assistant does not find the proxy | **Proxy** is on and the device restarted; the status card shows an advert rate; Home Assistant is in the same network (mDNS does not cross networks); the access lists do not block it |
| No advertisements arrive | Devices nearby are sending; **Min RSSI** and **Max rate** are sensible; Allow / Deny lists |
| Web server or MQTT stops, device reboots with the proxy on | Not enough free heap: switch off Wi-Fi, WireGuard or the proxy itself; watch the heap bars on the dashboard and the status card |
| A device cannot be read over GATT | Known limit; bring it closer and retry |
| A sensor does not show up in Read sensors | It is added (**Nearby** / *Add by address*); encrypted devices have their key; **Min RSSI**; the device may send rarely |
