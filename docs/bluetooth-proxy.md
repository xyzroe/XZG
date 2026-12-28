# Bluetooth

The gateway can use its Bluetooth radio in one of three ways:

| Mode | What it does |
|---|---|
| **Off** (default) | Bluetooth is off and its memory is free |
| **Proxy** | Everything the gateway hears goes to Home Assistant, which decodes it ([ESPHome Bluetooth proxy](https://esphome.io/components/bluetooth_proxy.html), port 6053). Connections to devices are possible |
| **Read sensors** | The gateway decodes sensors, buttons, scales and beacons itself and sends their values over MQTT, also to Home Assistant and HOMEd. It only listens and never connects to a device |

The mode is chosen on the **Bluetooth** page in the menu, below Zigbee. The gateway restarts after saving.

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<id>` = address of the device in lower case without colons (e.g. `a4c138010203`).

## Off

Bluetooth is off by default. While it is off, the Bluetooth controller memory (about 100 KB) is released at boot.

## Proxy

The gateway acts as an **ESPHome Bluetooth proxy**: it forwards raw BLE advertisements and GATT operations (connect, services, read, write, notify) to Home Assistant.

### Requirements

- ESP32 (classic) or ESP32-S3. On the ESP32 classic (BLE 4.2) only legacy advertising works, no Coded/2M PHY; it behaves the same on all boards with that chip. On ESP32-S3 boards with PSRAM the BLE host memory is taken from PSRAM, which leaves much more internal heap.
- The Bluetooth radio is shared with Wi-Fi, so Ethernet is preferred.

### Who connects

- **Home Assistant** through the ESPHome integration, over the ESPHome Native API on **TCP 6053**. Discovery is automatic through mDNS (`_esphomelib._tcp`, registered only while the proxy is enabled).
- Several API clients may connect at once.
- The device identifies itself with its Ethernet MAC, so its identity in Home Assistant stays stable.
- The IP allow/deny lists apply to this port (row "Bluetooth proxy API (ESPHome)" on the access page).

### Settings

| Setting | Description | Default |
|---|---|---|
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

### Proxy status

- Scanning works (about 12-18 adverts/s measured). GATT connects work but are not fully reliable: in a 20-connect test 13 succeeded, 6 hit radio errors, 1 timed out.
- Pair, unpair and clear-cache are implemented, but pairing is untested on real peripherals.
- Noise encryption on the board and Home Assistant connect tuning are still open items.

!!! note "Known quirks"
    Some UI hints differ from the code: the connection limit is clamped to 1-3 although the hint says 1-4, and the scan interval unit is not consistent between the hint and the code.

## Read sensors

The gateway decodes BLE sensors, buttons, scales and beacons itself and sends their values over MQTT. It only listens and never connects to a device.

### Formats

BTHome v1 and v2, Xiaomi MiBeacon, ATC1441 and pvvx, Mi scales 1 and 2, iBeacon, Eddystone, iTAG, standard services (temperature, humidity, battery), Espruino. Any other device with a fixed address can be added for presence. Details and models: [BLE_PROTOCOLS.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_PROTOCOLS.md).

> The formats were checked with the published examples and with a simulator over the air (53 devices, all values), **not with real sensors**.

### Devices

![Bluetooth page in the mode Read sensors, tab Devices: a card per added device](assets/images/wiki/ble-page.png)

- **Nearby** searches while the tab is open and lists devices that are not added yet. Many sensors send only once in a while: press the button of a remote or open the door. *Add by address* adds a device that is not in the list now.
- **Devices** has a card for each added device. A click opens it: name, on/off, key, body data of a scale, delete. Only added devices are sent over MQTT, at most 32.

### Key

Encrypted devices need their key ("bindkey", 32 hex digits, 24 for old Xiaomi devices). It is made when the device is paired with its app and cannot be read over the air. The page shows only that a key is stored.

### Scale

The body fat needs height, year of birth and sex of one person and a Mi scale 2. It is an estimate, not a medical value, and differs from the Mi app.

### Settings

| Key | Default | Meaning |
|---|---|---|
| `bleRole` | 0 | 0 off, 1 proxy, 2 read sensors |
| `bleScanInt`, `bleScanWin` | 100, 50 | How often and how long a scan listens, ms. Equal values = always |
| `bleRssiMin` | -95 | Weaker devices are ignored, dBm |
| `bleAvail` | 30 | Minutes without a packet until a device is offline (beacons: away) |
| `blePubInt` | 10 | Shortest time between two messages of a device, s. Buttons, doors and motion are sent at once |

The other `ble...` keys belong to the proxy. A gateway that had the proxy on before the update keeps it.

## MQTT

| Topic | Content |
|---|---|
| `<topic>/ble/<id>/state` | Retained JSON with all values: `{"rssi":-67,"temperature":21.4,"door":false}`; `null` = not received since the start |
| `<topic>/ble/<id>/event/<key>` | A button or dimmer: `{"event_type":"press"}`; `<key>` = `button`, `button_2`, `dimmer` … |
| `<topic>/ble/<id>/avail` | Retained `online` / `offline` |

Nothing is received over MQTT. Devices are changed on the web page or over HTTP: `GET /api/ble/status`, `/devices`, `/nearby`, `POST /api/ble/add`, `/set`, `/delete`. All formats and errors: [BLE_INTERFACES.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_INTERFACES.md). They need the web login if it is on.

**Home Assistant** and **HOMEd** discovery follow the switches on the MQTT page. Every Bluetooth device becomes a device of its own with the matching entities: sensors with class and unit, on/off sensors, `event` entities for buttons, `presence` for beacons. HOMEd shows a button as `action` and needs its Custom service 2.2.0 or newer.

- Renaming keeps topics, entities and history. HOMEd keeps the first name.
- Deleting removes the device from both. In the modes *Off* and *Proxy* the devices stay, but are `offline`.
- HOMEd does not notice when the gateway itself goes offline.

## Storage and backup

Devices are stored in `/persist/ble/devices.json`. They survive updates, but not a clean install with the `-full.bin` file. The backup on the Tools page contains them **with their keys in plain text**: keep the file private.

## Memory and size

Bluetooth starts only with 40000 bytes of free internal memory. From one minute after the start it also stops when less than 10 KB, or no single block of 6 KB, stays free for 10 seconds: the rest of the gateway needs the memory more. The page then says so, Bluetooth stays off until the next restart, and the devices can still be edited.

Free internal memory while pages load, now / lowest since the start (component v0.3.0):

| | Off | Proxy, Home Assistant connected | Read sensors, no devices |
|---|---|---|---|
| T-ETH-Lite with PSRAM: Ethernet, Zigbee, MQTT, IR | 132 / 116 KB | 69 / 55 KB | 66 / 51 KB |
| The same with PSRAM switched off | 118 / 77 KB | 33 / 4 KB | 42 / 3 KB |

The lowest value without PSRAM is a short moment of the start. With 32 devices, 16 of them encrypted, 35 KB stayed free there.

`CONFIG_XZG_BLE_PARSE=n` in `sdkconfig.defaults` builds the firmware without *Read sensors*: the proxy stays, the page hides the mode.

## Troubleshooting

| Problem | Check |
|---|---|
| Home Assistant does not find the proxy | **Proxy** mode is on and the device was restarted after saving; the browser shows the status card with a live advertisement rate; Home Assistant is on the same network (discovery goes over mDNS, which does not cross networks); the address of Home Assistant is not blocked by the access lists for the *Bluetooth proxy API (ESPHome)* service |
| No advertisements arrive | No BLE devices nearby are sending; **Min RSSI** is not too high; the device is not in the **Deny list** (or is missing in the **Allow list**, when one is set); **Max rate** is not set too low |
| Web server or MQTT stops, device reboots with the proxy on | Not enough free heap: switch off Wi-Fi, WireGuard or the proxy itself; watch the heap bars on the dashboard and the status card |
| A device cannot be read over GATT | Known limit: GATT connections work but are not fully reliable; bring the device closer and retry. Noise encryption is not finished either |
| A sensor is not showing up in Read sensors | The device is not added yet (use **Nearby** or *Add by address*); encrypted devices need their key; **Min RSSI** is not too high; the device sends only occasionally (press the button of a remote or open the door) |
