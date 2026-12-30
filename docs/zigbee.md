# Zigbee coordinator

XZG can run **its own Zigbee network** without Zigbee2MQTT or ZHA: the gateway is the coordinator, devices are paired and controlled on the **Zigbee** page and published to MQTT, Home Assistant and HOMEd.

Use it when you have no Zigbee2MQTT/ZHA server or want a small network. For large networks or devices the description library does not know, use Zigbee2MQTT/ZHA through the [serial bridge](serial-zigbee.md).

!!! note
    A UART runs either the local coordinator or the TCP bridge, not both.

The header of the Zigbee page (`/zigbee`) shows the network state (*running*, *starting*, *stopped*, *error*), the device count, coordinator details and **Permit join** (60, 180 or 254 s).

## Turning it on

Open the **Settings** tab of the Zigbee page:

| Setting | Description | Default |
|---|---|---|
| Connection | *Disabled*, **UART 1**, **UART 2** (radio on the board) or **Remote, TCP bridge** (a radio on another gateway, for example `tcp://<ip>:6638`) | Disabled |
| Radio type | TI Z-Stack (CC2652 and similar), EZSP, ZBOSS, ZiGate, ESP Zigbee | – |
| Coordinator address | For *Remote, TCP bridge* only | – |
| Baud rate | *Auto (by radio type)*: 460800 for ZBOSS, otherwise 115200; for EZSP the speed is measured. Or 115200 / 230400 / 460800 / 921600 | Auto |
| TX power | Transmit power of the radio, applied live without a restart. *Default (radio firmware)* or a value from the list (the radio accepts only what its firmware build supports). *In effect* shows what the radio reports. Legal limit in the EU: 10 dBm EIRP (antenna gain included) | Default |
| Device limit | 1-400; lowered to what the board allows, see [Memory](#memory) | 150 |

A UART without pins, in USB mode or with role *Raw* cannot run the coordinator. Changing connection, radio type or channel restarts the device.

![Zigbee page, Settings tab](assets/images/wiki/zigbee-settings.png)

### Network parameters

**Current network** shows channel, PAN ID, extended PAN ID and network key of the network in the radio.

**New network** is used only when the radio has no network yet: channel, PAN ID (`0001`-`FFFD`), extended PAN ID (16 hex digits) and network key (32 hex digits). Empty fields are generated. A network already in the radio is always **kept**, also after changing radio type, port or address, so paired devices stay.

**Overwrite the network in the radio** forms a new network with the values above. **All paired devices are lost** and must be paired again.

## Pairing a device

1. Press **Permit join** (**Stop** closes it).
2. Put the device into pairing mode (usually: hold its button for 5-10 s).
3. The device appears as a card and is interviewed. If the description library knows the model, its properties and controls are shown; otherwise it works in *generic* mode with the standard clusters.

Above the device limit new devices are rejected.

## Devices tab

![Zigbee page, Devices tab with device cards](assets/images/wiki/zigbee-devices.png)

Cards show values, controls, last seen and link quality; search covers name, IEEE and model. Offline devices are greyed out. Device pictures come from zigbee2mqtt.io (browser needs internet); a switch at the bottom of the Settings tab turns them off.

Click a card to open the device dialog:

![Zigbee page, device dialog with State and Device tabs](assets/images/wiki/zigbee-device-dialog.png)

| Tab | Content |
|---|---|
| State | All values with controls; thermostats get a climate card |
| Device | Name (*Rename*, 1-47 characters), description, manufacturer, model, IEEE, network address, type, power source, firmware, interview state; **Interview again**, **Remove** (the device is told to leave), **Force remove** (only forget it here, for devices that do not answer); the **Firmware (OTA)** section |
| Advanced | Groups, Binds, Reporting, Clusters / Endpoints, attributes, Options (device options as JSON), Diagnostics |

## Firmware update of Zigbee devices (OTA)

Devices are updated with a file you upload, in **Firmware (OTA)** on the *Device* tab of the device dialog:

![Device dialog, Device tab with the Firmware (OTA) section](assets/images/wiki/zigbee-device-ota.png)

1. **Query device** reads the current version, manufacturer code and image type (sleeping devices answer only when they wake up).
2. Choose the file (`.ota`, `.zigbee` or `.bin`); it is stored in the `persist` partition.
3. The file is checked against the device (manufacturer code, image type, hardware version, version, header). **A file that does not match may brick the device**; flashing it needs *I understand*.
4. **Start update**. Progress, speed and remaining time are shown; **Cancel** stops it. Battery devices can take a long time.
5. At the end choose whether to **keep the file** for other devices of the same model.

**Transfer settings** (block size 8-64 bytes, pause 0-5000 ms) help on weak links and apply to a running update too.

Limits:

- One update at a time, one stored file.
- The file must fit into free `persist` space: fine on 8 MB (2 MB) and 16 MB (4 MB) boards for usual 200-600 KB images; **on 4 MB boards (256 KB `persist`) only small images fit**.

HTTP API of the OTA functions: [HTTP API](http_api.md#zigbee-device-ota).

## Map

**Map** draws the network from the neighbor tables (**Scan network**), with filters for link types, bindings, LQI and labels.

![Zigbee page, Map tab](assets/images/wiki/zigbee-map.png)

## Groups

**Groups** manages Zigbee groups and their members (device endpoints) and controls a group (on/off, level). A group is published to MQTT and Home Assistant like a device.

![Zigbee page, Groups tab with one group and its members](assets/images/wiki/zigbee-groups.png)

## Where the data is stored

| Data | Where | Survives |
|---|---|---|
| Network parameters (channel, PAN, key) | NVS (settings) | updates; **not** a factory reset |
| Devices, groups, description cache, OTA file | `persist` partition | updates, web file updates and factory reset; erased only by a clean USB install (`-full.bin`) |

An unreadable `persist` partition is not formatted: the data is kept, the Partitions card shows *corrupt* ([Tools](tools.md#debug-tab)) and Zigbee data goes to the web file system meanwhile.

## MQTT and Home Assistant

With MQTT on, devices are published under the base topic:

| Topic | Content |
|---|---|
| `<topic>/zigbee/status` | Retained network state: state, adapter, channel, PAN, permit join, number of devices |
| `<topic>/zigbee/<ieee>/state` | JSON with the device values, for example `{"status":"on","power":12.3,"linkQuality":120}`; multi-endpoint devices get keys like `status_2` |
| `<topic>/zigbee/<ieee>/avail` | Retained `online` / `offline` (mains devices: after 10 min of silence, battery devices: 25 h) |
| `<topic>/zigbee/<ieee>/set` | JSON command, for example `{"status":"on"}`; or `<topic>/zigbee/<ieee>/set/<property>` with a raw value |
| `<topic>/zigbee/cmd/<name>` | `permitJoin {"time":180}`, `remove`, `rename`, `reinterview`, `bind` |
| `<topic>/zigbee/event` | Joined / left / interviewed events |

Home Assistant and HOMEd discovery follow the switches and prefixes of the [MQTT page](mqtt.md); changing only those applies without a restart.

## Radio tools

| Tool | What it does |
|---|---|
| **Radio counters** | On the **Coordinator** tab. Counts sent frames, send failures, *No ACK*, *Channel busy (CCA)*, *No route* and, if the radio delivers them, MAC / APS retries and serial (ASH) errors. Only the values your radio provides are shown; **Reset counters** starts again. Z-Stack counts only send results of unicast frames to joined devices, so without devices the counters stay at 0 |
| **Channel scan** | Listens on channels 11-26 and shows the energy per channel (lower bar = quieter channel; Wi-Fi channels are marked). Choose the quietest channel in **Channel** under Settings. Start it on the **UARTs** page, card **Channel scan**; see [Serial bridge](serial-zigbee.md#radio-tools) |
| **Erase network (NV)**, **IEEE address** | On the **UARTs** page, card **Radio tools**; see [Serial bridge](serial-zigbee.md#radio-tools) |

![Coordinator dialog with radio counters](assets/images/wiki/zigbee-counters.png)

A new channel may need re-pairing on some devices. While the local network runs, a scan pauses its traffic for a few seconds.

## Memory

The effective device limit depends on PSRAM and `persist` size (5 KB per device):

| PSRAM | Limit |
|---|---|
| none | **24** |
| < 1 MB | 48 |
| 1-3 MB | 200 |
| ≥ 3 MB | 400 |

A 4 MB board (256 KB `persist`) allows at most 48. Saved devices above the limit stay on flash and return when the limit is raised. Without PSRAM keep Bluetooth and WireGuard off while running the coordinator.

## Troubleshooting

| Problem | Check |
|---|---|
| "That UART cannot run the coordinator" | Set TX/RX pins and a role other than Raw on the Hardware page; switch the UART out of USB mode ([UARTs](serial-zigbee.md)) |
| Zigbee2MQTT/ZHA cannot connect | The coordinator owns that UART, its TCP port is closed. Turn the coordinator off or use the other UART |
| New device does not appear | Permit join is open; the device is in pairing mode; the device limit is not reached |
| Device shows generic values only | The device description library does not know the model, or the gateway has no internet to download it |
| OTA file refused ("No space for the file") | The `persist` partition is too small (4 MB boards: 256 KB); only small images fit |
| Devices vanished after an update | Updates do not touch `persist`. If the Partitions card shows *corrupt*, the data is kept — report it |
| Status stays *starting* | The radio does not answer: check UART role and baud |
