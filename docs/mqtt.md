# MQTT & Home Assistant

XZG can publish its status to an MQTT broker, accept commands over MQTT and announce itself to Home Assistant (MQTT discovery) and to HOMEd.

Throughout this page `<topic>` is the **Base topic** setting (default `XZG`), `<deviceId>` is the device ID of the gateway and `<haPrefix>` is the Home Assistant **Discovery prefix** (default `homeassistant`).

## Enabling in three steps

**When to use it:** you want the gateway itself in Home Assistant (sensors, buttons, an update entity), in HOMEd, or its state and log lines in your own MQTT setup. Without a broker everything else — the serial bridge and the local Zigbee coordinator — works as well.

1. Open the **MQTT** page and turn on **Enable** in the card *MQTT broker*.
2. Enter the **Server** and **Port** of your broker, optionally **Username** and **Password**. Leave the other fields at their defaults.
3. Press **Save**. The device restarts and connects; the status card at the top of the page then shows *Connected*.

Home Assistant finds the gateway automatically when *Enable Auto Discovery* is on and the **Discovery prefix** matches the one of your Home Assistant MQTT integration.

## Settings

All settings are on the **MQTT** page of the web interface.

![MQTT page: MQTT broker, Home Assistant and HOMEd cards, status card on top](assets/images/wiki/mqtt-settings.png)

### Card "MQTT broker"

| Setting | Description | Default |
|---|---|---|
| Enable | Activates MQTT. | off |
| Server | Broker host name or IP. Max 60 characters. | empty |
| Port | Broker port, 1-65535. | 1883 |
| Username | Optional. Max 128 characters. Sent only if not empty. | empty |
| Password | Optional. **Max 128 characters** (tokens work). Sent only if the username/password is not empty. | empty |
| Base topic | Prefix of all topics. 5-50 characters; letters, digits, `_`, `-` and `/`, must start and end with a letter or digit. | `XZG` |
| Publish interval | How often the state is published, in seconds (10-36000). | 60 |
| Reconnect interval | Delay between reconnect attempts, in seconds (1-90; effective minimum is 5). | 15 |

### Card "Home Assistant"

| Setting | Description | Default |
|---|---|---|
| Enable Auto Discovery | Publish Home Assistant MQTT discovery configs. | on |
| Discovery prefix | Home Assistant discovery prefix. Max 40 characters. | `homeassistant` |

### Card "HOMEd"

| Setting | Description | Default |
|---|---|---|
| Enable Auto Custom | Announce the gateway to HOMEd (custom device). | off |
| HOMEd topic prefix | HOMEd topic prefix. Max 40 characters. | `homed` |

!!! warning "Saving restarts the gateway"
    Saving the MQTT settings reboots the device.

!!! note "No TLS"
    The connection is always plain `mqtt://`. TLS is not supported.

The status card shows **Connected for**, **Messages sent / received** and the **Server**, with the state Connected / Disconnected.

## Connection

- Client ID: `<deviceId>-mqtt`, keep-alive 30 s.
- Last Will: `<topic>/status` = `offline` (retained). On connect the gateway publishes `online` (retained).
- The gateway subscribes to `<topic>/cmd/+` and, if discovery is on, to `<haPrefix>/status` (Home Assistant birth message).

## Topics

| Topic | Direction | Content |
|---|---|---|
| `<topic>/status` | out, retained | `online` / `offline` availability |
| `<topic>/state` | out, not retained | state JSON, every *Publish interval* |
| `<topic>/update` | out | firmware update JSON |
| `<topic>/cmd/<name>` | in | commands (see below) |
| `<topic>/log` | out | log lines, if the MQTT log sink is enabled (see [Logs](logs.md)) |
| `<haPrefix>/<component>/<deviceId>/<id>/config` | out, retained | Home Assistant discovery |
| `<haPrefix>/status` | in | `online` from Home Assistant triggers re-announcement |
| `<homedPrefix>/command/custom` | out | HOMEd device announcement |

### `<topic>/status`

!!! example "<topic>/status"
    `online` when connected. If the connection breaks, the broker publishes `offline` (Last Will).

### `<topic>/state`

!!! example "<topic>/state"
    ``` json
    {
        "temp": 42.5,
        "cpu": 3,
        "heap": 180,
        "uptime": 3600,
        "clients": 1,
        "ip": "192.168.1.50",
        "link": "eth",
        "ver": "1.0.0",
        "radio": "znp 20260101",
        "night": false,
        "nightOn": false,
        "ledPwr": false,
        "ledUsb": false,
        "reconn": 0
    }
    ```

| Key | Meaning |
|---|---|
| `temp` | Chip temperature, °C (with the configured offset); `null` if not measurable |
| `cpu` | CPU load, % |
| `heap` | Free heap, kB |
| `uptime` | Uptime, seconds |
| `clients` | Connected TCP bridge clients |
| `ip` | IP address |
| `link` | `eth` or `wifi` |
| `rssi` | Wi-Fi signal, dBm; `null` without a Wi-Fi connection |
| `ver` | Firmware version |
| `radio` | Radio type and firmware, e.g. `znp 20260101`; `null` if unknown |
| `night` | Night mode enabled |
| `nightOn` | Night window active right now |
| `ledPwr`, `ledUsb` | Power / USB LED switched off |
| `reconn` | MQTT reconnects since boot |

### `<topic>/update`

!!! example "<topic>/update"
    ``` json
    {
        "installed_version": "1.0.0",
        "latest_version": "1.0.1",
        "title": "XZG firmware",
        "release_summary": "…",
        "release_url": "https://…",
        "in_progress": false,
        "update_percentage": null
    }
    ```
    Published on connect, with every state publish, after an update check or state change, and during a download (at most once per second). `update_percentage` is 0-100 while downloading, otherwise `null`.

## Commands

Publish to `<topic>/cmd/<name>`.

!!! warning "<topic>/cmd/<name>"
    Commands are ignored while the gateway is in flash mode, and radio commands are refused when the radio is busy or no sequence exists for the configured UART role.

| `<name>` | Payload | Action |
|---|---|---|
| `rst` | any | Restart the radio |
| `rejoin` | any | Router rejoin |
| `bsl` | any | Enter the radio bootloader (MQTT is paused) |
| `restart` | any | Restart the ESP |
| `updcheck` | any | Check for a new firmware release |
| `update` | `INSTALL` (case-insensitive) | Install the available release; any other payload is ignored |
| `night`, `ledpwr`, `ledusb` | `ON`/`OFF` (also `true`/`false`/`1`/`0`) | Set and save the option, state is republished immediately |

## Home Assistant discovery

With **Enable Auto Discovery** on, the gateway publishes retained configs to `<haPrefix>/<component>/<deviceId>/<id>/config` once per boot, and again whenever Home Assistant sends `online` on `<haPrefix>/status`. All entities belong to one device named `<deviceId>`; unique IDs are `<deviceId>-<id>`, availability is `<topic>/status`.

| Type | ID | Name | Notes |
|---|---|---|---|
| Sensor | temp | Temperature | °C |
| Sensor | cpu | CPU load | %, diagnostic |
| Sensor | heap | Free heap | kB, diagnostic |
| Sensor | uptime | Uptime | s, diagnostic |
| Sensor | rssi | Wi-Fi signal | dBm, diagnostic |
| Sensor | ip | IP address | diagnostic |
| Sensor | fw | Firmware | diagnostic |
| Sensor | radio | Radio firmware | diagnostic |
| Sensor | clients | Bridge clients | |
| Button | rst | Restart radio | |
| Button | rejoin | Router rejoin | |
| Button | bsl | Enter bootloader | config |
| Button | restart | Restart ESP | config |
| Button | updcheck | Check for updates | config |
| Switch | night | Night mode | config |
| Switch | ledpwr | Power LED off | config |
| Switch | ledusb | USB LED off | config |
| Update | fw | Firmware update | ESP firmware only, installs via `cmd/update` = `INSTALL` |

!!! note "Radio firmware"
    There is no update entity for the radio (Zigbee) firmware; flash it from the **UARTs** page ([Radio firmware](serial-zigbee.md#radio-firmware)). Zigbee *end devices* are updated on the Zigbee page, see [Zigbee coordinator](zigbee.md#firmware-update-of-zigbee-devices-ota).

!!! warning "Upgrading from an older release"
    The old discovery used different entities. Delete the old entities in Home Assistant, because Home Assistant keeps their unique IDs.

## HOMEd

With **Enable Auto Custom** on, the gateway sends one `updateDevice` command per boot to `<homedPrefix>/command/custom`. It exposes the same sensors (temperature, CPU load, free heap, uptime, clients, RSSI, IP, connection, firmware, radio firmware, reconnects, night active), toggles (night mode, power LED off, USB LED off) and buttons (restart, radio reset, radio bootloader, router rejoin), bound to `<topic>/state` and `<topic>/cmd/<name>`. HOMEd control messages on `<homedPrefix>/td/custom/<id>`, e.g. `{"nightMode":true}`, are forwarded to the command topics.

## Zigbee devices

When the [local Zigbee coordinator](zigbee.md) runs, its devices and groups are published under `<topic>/zigbee/...` (state, availability, set commands) and announced to Home Assistant and HOMEd with the same discovery switches and prefixes as the gateway itself. Saving only the discovery switches on the MQTT page applies without a restart. Topic list: [Zigbee coordinator](zigbee.md#mqtt-and-home-assistant).

## Bluetooth devices

In the **Read sensors** mode, each added Bluetooth device is published under `<topic>/ble/<id>/` where `<id>` is the device address in lower case without colons (e.g. `a4c138010203`):

| Topic | Content |
|---|---|
| `<topic>/ble/<id>/state` | Retained JSON with all values; `null` = not received since the start |
| `<topic>/ble/<id>/event/<key>` | A button or dimmer press: `{"event_type":"press"}` |
| `<topic>/ble/<id>/avail` | Retained `online` / `offline` |

Discovery for **Home Assistant** and **HOMEd** follows the switches on this page. Every Bluetooth device becomes a device of its own with the matching entities: sensors with class and unit, on/off sensors, `event` entities for buttons, `presence` for beacons. Full details: [Bluetooth](bluetooth-proxy.md#mqtt).

## Infrared (IR)

With an IR transmitter and/or receiver wired up, the gateway publishes under `<topic>/ir/...`: received codes, command results, retained status, presets and device lists, and in-topics to send a code (`<topic>/ir/send`), press a key or set an air conditioner / fan. Retained commands are ignored. Codes and devices are changed only on the web page or over HTTP. Full topic list: [Infrared](infrared.md#mqtt).

## Flash mode

While the radio firmware is being flashed, MQTT is suspended: nothing is published, commands are ignored and the periodic state cycle is skipped. Publishing resumes afterwards.

## Troubleshooting

- **Shows Disconnected:** check Server and Port. The gateway always connects with plain `mqtt://` (no TLS option in the web interface), so point it at a non-TLS listener.
- **Authentication fails:** username and password are limited to 128 characters each. Credentials are sent only if the field is not empty, so an anonymous broker must not require them.
- **Entities missing in Home Assistant:** make sure *Enable Auto Discovery* is on and the Discovery prefix matches Home Assistant's. The gateway re-announces when Home Assistant publishes `online` on `<haPrefix>/status` (its birth message), so restarting Home Assistant or its MQTT integration triggers it.
- **Duplicate or stale entities after upgrade:** remove the old entities in Home Assistant.
- **Base topic rejected:** use 5-50 characters from letters, digits, `_`, `-`, `/`, starting and ending with a letter or digit.
- **Commands do nothing:** they are ignored in flash mode; `update` needs the payload `INSTALL`.
- **Reconnects:** `reconn` in the state JSON counts reconnects since boot.
