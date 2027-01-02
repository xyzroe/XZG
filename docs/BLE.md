# Bluetooth

The gateway can use its Bluetooth radio in one of two ways, or not at all. Component: [xzg_ble_component](https://github.com/xyzroe/xzg_ble_component).

| Mode | What it does |
|---|---|
| **Off** (default) | Bluetooth is off and its memory is free |
| **Proxy** | everything the gateway hears goes to Home Assistant, which decodes it ([ESPHome Bluetooth proxy](https://esphome.io/components/bluetooth_proxy.html), port 6053). Connections to devices are possible |
| **Read sensors** | the gateway decodes sensors, buttons, scales and beacons itself and sends their values over MQTT, also to Home Assistant and HOMEd. It only listens and never connects to a device |

The mode is chosen in **Settings → General → Modules** ([MODULES.md](MODULES.md)); the page **Bluetooth** in the menu is shown while a mode other than *Off* is set. The gateway restarts after saving.

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<id>` = address of the device in lower case without colons (`a4c138010203`).

## Read sensors
Formats: BTHome v1 and v2, Xiaomi MiBeacon, ATC1441 and pvvx, Mi scales 1 and 2, iBeacon, Eddystone, iTAG, standard services (temperature, humidity, battery), Espruino. Any other device with a fixed address can be added for presence. Details and models: [BLE_PROTOCOLS.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_PROTOCOLS.md).

> The formats were checked with the published examples and with a simulator over the air (53 devices, all values), **not with real sensors**.

- **Nearby** searches while the tab is open and lists devices that are not added yet. Many sensors send only once in a while: press the button of a remote or open the door. *Add by address* adds a device that is not in the list now.
- **Devices** has a card for each added device. A click opens it: name, on/off, key, body data of a scale, delete. Only added devices are sent over MQTT, at most 32.
- **Key:** encrypted devices need their key ("bindkey", 32 hex digits, 24 for old Xiaomi devices). It is made when the device is paired with its app and cannot be read over the air. The page shows only that a key is stored.
- **Scale:** the body fat needs height, year of birth and sex of one person and a Mi scale 2. It is an estimate, not a medical value, and differs from the Mi app.

### Settings
| Key | Default | Meaning |
|---|---|---|
| `bleRole` | 0 | 0 off, 1 proxy, 2 read sensors |
| `bleScanInt`, `bleScanWin` | 100, 50 | how often and how long a scan listens, ms. Equal values = always |
| `bleRssiMin` | -95 | weaker devices are ignored, dBm |
| `bleAvail` | 30 | minutes without a packet until a device is offline (beacons: away) |
| `blePubInt` | 10 | shortest time between two messages of a device, s. Buttons, doors and motion are sent at once |

**Zigbee slows down with the Bluetooth on?** The Zigbee radio is a separate chip (e.g. CC2652) and the ESP coexistence arbitration does not touch it. The slowdown is 2.4 GHz interference between the ESP antenna (Wi-Fi and Bluetooth scanning) and the antenna of the Zigbee chip. Keep the antennas apart, prefer Ethernet, put the Zigbee channel away from the Wi-Fi channel (Zigbee 15/20/25/26 against Wi-Fi 1/6/11), and lower the scan duty: make `bleScanWin` smaller than `bleScanInt`.

The other `ble...` keys belong to the proxy. A gateway that had the proxy on before the update keeps it.

## MQTT
| Topic | Content |
|---|---|
| `<topic>/ble/<id>/state` | retained JSON with all values: `{"rssi":-67,"temperature":21.4,"door":false}`; `null` = not received since the start |
| `<topic>/ble/<id>/event/<key>` | a button or dimmer: `{"event_type":"press"}`; `<key>` = `button`, `button_2`, `dimmer` ... |
| `<topic>/ble/<id>/avail` | retained `online` / `offline` |

Nothing is received over MQTT. Devices are changed on the web page or over HTTP: `GET /api/ble/status`, `/devices`, `/nearby`, `POST /api/ble/add`, `/set`, `/delete`. All formats and errors: [BLE_INTERFACES.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_INTERFACES.md). They need the web login if it is on.

**Home Assistant** and **HOMEd** discovery follow the switches on the MQTT page. Every Bluetooth device becomes a device of its own with the matching entities: sensors with class and unit, on/off sensors, `event` entities for buttons, `presence` for beacons. HOMEd shows a button as `action` and needs its Custom service 2.2.0 or newer.

- Renaming keeps topics, entities and history. HOMEd keeps the first name.
- Deleting removes the device from both. In the modes *Off* and *Proxy* the devices stay, but are `offline`.
- HOMEd does not notice when the gateway itself goes offline.

## Storage and backup
Devices are stored in `/persist/ble/devices.json`. They survive updates, but not a clean install with the `-full.bin` file. The backup on the Tools page contains them **with their keys in plain text**: keep the file private.

## Memory and size
Bluetooth starts only with 40000 bytes of free internal memory. From one minute after the start it also stops when less than 10 KB, or no single
block of 6 KB, stays free for 10 seconds: the rest of the gateway needs the memory more. The page then says so, Bluetooth stays off until the next
restart, and the devices can still be edited.

Measured with the variant `esp32-4mb` (app partition 2228224 B), component v0.2.0:

| | with parser (default) | `XZG_BLE_PARSE=n` |
|---|---|---|
| Firmware file | 1858896 B | 1817856 B |
| Free in the app partition | 369328 B | 410368 B |
| Bluetooth component, flash | 56312 B | 27060 B |
| Bluetooth component, static RAM | 3162 B | 2648 B |

The web files take 417727 B (557056 B in blocks of 4 KB) of the 720896 B partition of a 4 MB device.

Free internal memory while pages load, now / lowest since the start (component v0.3.0):

| | Off | Proxy, Home Assistant connected | Read sensors, no devices |
|---|---|---|---|
| T-ETH-Lite with PSRAM: Ethernet, Zigbee, MQTT, IR | 132 / 116 KB | 69 / 55 KB | 66 / 51 KB |
| The same with PSRAM switched off | 118 / 77 KB | 33 / 4 KB | 42 / 3 KB |

The lowest value without PSRAM is a short moment of the start. With 32 devices, 16 of them encrypted, 35 KB stayed free there.

`CONFIG_XZG_BLE_PARSE=n` in `sdkconfig.defaults` builds the firmware without *Read sensors*: the proxy stays, Modules does not offer that mode.
