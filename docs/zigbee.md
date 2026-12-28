# Zigbee coordinator

Besides the serial bridge (Zigbee2MQTT or ZHA talk to the radio through the network — see [UARTs & serial bridge](serial-zigbee.md)), XZG can run **its own Zigbee network**. The gateway is then the coordinator: devices are paired, shown and controlled on the **Zigbee** page, and published to MQTT, Home Assistant and HOMEd. No Zigbee2MQTT or ZHA is needed.

**When to use it:** you have no server for Zigbee2MQTT/ZHA, or you want a small network maintained by the gateway itself. For large networks or devices the built-in description library does not know yet, Zigbee2MQTT or ZHA through the serial bridge remain the better choice.

!!! note
    A radio line is used either by the local coordinator or by the serial bridge, not by both. With the local coordinator on a UART, that UART's TCP bridge is not available to Zigbee2MQTT / ZHA.

The Zigbee page (`/zigbee`) is the second entry in the menu. Its header shows the state of the network (*running*, *starting*, *stopped*, *error*), the number of devices, a button with coordinator details, and **Permit join** with a time of 60, 180 or 254 s.

## Turning it on

Open the **Settings** tab of the Zigbee page:

| Setting | Description | Default |
|---|---|---|
| Connection | *Disabled*, **UART 1**, **UART 2** (radio on the board) or **Remote, TCP bridge** (a radio on another gateway, for example `tcp://<ip>:6638`) | Disabled |
| Radio type | TI Z-Stack (CC2652 and similar), EZSP, ZBOSS, ZiGate, ESP Zigbee | – |
| Coordinator address | For *Remote, TCP bridge* only | – |
| Baud rate | *Auto (by radio type)*: 460800 for ZBOSS, otherwise 115200; for EZSP the speed is measured. Or 115200 / 230400 / 460800 / 921600 | Auto |
| Description library URL | Where device descriptions are downloaded from (default: the `ddb` branch of `xyzroe/xzg_zigbee_coordinator`). Empty = generic devices only |
| Device limit | Maximum number of devices, 1-400, default 150. The firmware lowers it to what the memory and the `persist` partition of the board allow (for example 24 without PSRAM) | 150 |

A UART that has no pins, is used as the USB bridge, or has the role *Raw* cannot run the coordinator ("That UART cannot run the coordinator"). Changing connection, radio type or channel restarts the device. The UART port mode *Zigbee coordinator* on the UARTs page is set from here.

![Zigbee page, Settings tab](assets/images/wiki/zigbee-settings.png)

### Network parameters

**Current network** shows channel, PAN ID, extended PAN ID and the network key (hidden, with *Show* and *Copy*) of the network the radio holds.

**New network** is used only when the radio has no network yet: channel, PAN ID (`0001`-`FFFD`), extended PAN ID (16 hex digits) and network key (32 hex digits). Empty fields are generated. A network that the radio already holds is always **kept**, also when you switch the radio type, port or address: the coordinator adopts it, so paired devices stay.

**Overwrite the network in the radio** deletes the network in the radio and forms a new one with the values above. **All paired devices are lost** and must be paired again; the page asks for confirmation.

## Pairing a device

1. Press **Permit join** (the header shows "Joining open for N s"; **Stop** closes it).
2. Put the device into pairing mode (usually: hold its button for 5-10 s).
3. The device appears as a card and is interviewed ("Getting to know the device: step N of M"). When the description library knows the model, its properties and controls are shown; otherwise it works in *generic* mode with the standard clusters.

If the device limit is reached, the new device is rejected ("Device limit reached").

## Devices tab

![Zigbee page, Devices tab with device cards](assets/images/wiki/zigbee-devices.png)

Each device is a card with picture, name, model, its values and controls (switches, levels, sensors), last seen time and link quality. Filter chips (All, Switches, ...), a search field (name, IEEE, model) and sorting help on larger networks. Battery devices show a battery icon with the level; mains and DC powered devices show none. Offline devices are greyed out.

Device pictures are loaded by the browser from zigbee2mqtt.io (needs internet); the switch at the bottom of the Settings tab turns this off.

Click a card to open the device dialog:

![Zigbee page, device dialog with State and Device tabs](assets/images/wiki/zigbee-device-dialog.png)

| Tab | Content |
|---|---|
| State | All values with controls. A climate device (thermostat) gets a climate card with a temperature dial and the mode buttons, the same card the IR air conditioner uses |
| Device | Name (*Rename*, 1-47 characters), description, manufacturer, model, IEEE, network address, type, power source, firmware, interview state; **Interview again**, **Remove** (the device is told to leave), **Force remove** (only forget it here, for devices that do not answer); the **Firmware (OTA)** section |
| Advanced | Groups, Binds, Reporting, Clusters / Endpoints, attributes, Options (device options as JSON), Diagnostics |

## Firmware update of Zigbee devices (OTA)

The coordinator is an OTA server (cluster 0x0019): an end device or router can be updated with a file you upload. The section **Firmware (OTA)** in the *Device* tab of the device dialog:

![Device dialog, Device tab with the Firmware (OTA) section](assets/images/wiki/zigbee-device-ota.png)

1. **Query device** reads the current version, manufacturer code and image type (sleeping devices answer only when they wake up).
2. Choose the update file (`.ota`, `.zigbee` or `.bin`). It is uploaded to the gateway and stored in the `persist` partition. Size, stack, header string and file version are shown.
3. The file is checked against the device: "The file matches the device." Otherwise the reason is shown (manufacturer code, image type, hardware version, same version, bad header); flashing a file that does not match may brick the device, so it needs *I understand*.
4. **Start update**. The device asks for the image and downloads it block by block. The card shows a **progress ring**; the dialog shows speed and remaining time, and **Cancel** stops it. Battery devices can take a long time.
5. At the end: "Update finished: old → new", and the question whether to **keep the file** for other devices of the same model, or delete it.

**Transfer settings** change block size (8-64 bytes) and the pause between blocks (0-5000 ms) for weak links; they apply to a running update too.

Limits:

- One update at a time ("Another OTA is running"), one stored file.
- The file must fit into the free space of `persist`: 2 MB on 8 MB boards and 4 MB on 16 MB boards are enough for usual images (200-600 KB); **on 4 MB boards (256 KB `persist`) only small images fit** ("No space for the file").

HTTP API of the OTA functions: [HTTP API](http_api.md#zigbee-device-ota).

## Map

**Map** draws the network from the neighbor tables of the coordinator and the routers (**Scan network**). Filters: router ↔ router, router ↔ end device, coordinator, bindings, LQI colour/width, labels. Nodes can be dragged.

![Zigbee page, Map tab](assets/images/wiki/zigbee-map.png)

## Groups

**Groups** creates and deletes Zigbee groups, adds members (device endpoints) and controls the whole group (on/off, level). A group is published to MQTT and Home Assistant like a device.

![Zigbee page, Groups tab with one group and its members](assets/images/wiki/zigbee-groups.png)

## Where the data is stored

| Data | Where | Survives |
|---|---|---|
| Network parameters (channel, PAN, key) | NVS (settings) | updates; **not** a factory reset |
| Devices, groups, description cache, OTA file | `persist` partition | updates, web file updates and factory reset; erased only by a clean USB install (`-full.bin`) |

A `persist` partition that cannot be read is not formatted: the data is kept, the Partitions card on the Debug tab shows *corrupt*, and the Zigbee data meanwhile goes to the web file system. See [Tools](tools.md#debug-tab).

## MQTT and Home Assistant

With MQTT on, every device is published under the base topic:

| Topic | Content |
|---|---|
| `<topic>/zigbee/status` | Retained network state: state, adapter, channel, PAN, permit join, number of devices |
| `<topic>/zigbee/<ieee>/state` | JSON with the device values, for example `{"status":"on","power":12.3,"linkQuality":120}`; multi-endpoint devices get keys like `status_2` |
| `<topic>/zigbee/<ieee>/avail` | Retained `online` / `offline` (mains devices: after 10 min of silence, battery devices: 25 h) |
| `<topic>/zigbee/<ieee>/set` | JSON command, for example `{"status":"on"}`; or `<topic>/zigbee/<ieee>/set/<property>` with a raw value |
| `<topic>/zigbee/cmd/<name>` | `permitJoin {"time":180}`, `remove`, `rename`, `reinterview`, `bind` |
| `<topic>/zigbee/event` | Joined / left / interviewed events |

Home Assistant and HOMEd discovery for Zigbee devices use the discovery switches and prefixes of the MQTT page (see [MQTT & Home Assistant](mqtt.md)). Saving only the discovery switches applies without a restart.

## Memory

Every device takes RAM and space in `persist`. Without PSRAM the effective limit is **24 devices**. With PSRAM it grows with the PSRAM size: 48 devices with less than 1 MB, 200 with 1 to 3 MB, 400 with 3 MB and more — and with the `persist` size of the board (5 KB per device; on a 4 MB board with 256 KB `persist` this gives 48). Saved devices above the limit stay on the flash and come back when the limit is raised. On boards without PSRAM keep the BT proxy and WireGuard off when you run the coordinator.

## Troubleshooting

| Problem | Check |
|---|---|
| "That UART cannot run the coordinator" | The UART has no TX/RX pins, is used as the USB bridge, or its role is Raw. Set pins/role on the Hardware page, switch the UART port back to Network ([UARTs & serial bridge](serial-zigbee.md)) |
| Zigbee2MQTT/ZHA cannot connect | The coordinator uses that UART now: its TCP port is closed. Turn the coordinator off or move it to the other UART |
| New device does not appear | Permit join is open (header shows the seconds); the device is in pairing mode; the device limit is not reached |
| Device shows generic values only | The description library does not know the model; check the library URL in the Settings tab and that the device has internet for the download |
| OTA file refused ("No space for the file") | The `persist` partition is too small (4 MB boards: 256 KB); only small images fit |
| Devices vanished after a web files update | Not with this firmware: Zigbee data lives in `persist`, which no update touches. If the Partitions card shows *corrupt*, the data is kept — report it |
| Status stays *starting* | The radio answers? Check the UART role and baud; the Zigbee page header shows the adapter state |
