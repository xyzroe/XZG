# MQTT, Home Assistant and HOMEd

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<ha>` = discovery prefix (default `homeassistant`).

## Topics

| Topic | Dir | Content |
|---|---|---|
| `<topic>/status` | out, retained | `online` / `offline` (LWT), used as availability |
| `<topic>/state` | out, every *update interval* s | JSON, see below |
| `<topic>/cmd/rst` | in | reset radio (any payload) |
| `<topic>/cmd/rejoin` | in | router rejoin (any payload) |
| `<topic>/cmd/bsl` | in | enter radio bootloader (any payload) |
| `<topic>/cmd/restart` | in | restart the ESP (any payload) |
| `<topic>/cmd/night` | in | `ON`/`OFF`: night mode enabled (saved) |
| `<topic>/cmd/ledpwr` | in | `ON`/`OFF`: LED 1 disabled (saved) |
| `<topic>/cmd/ledusb` | in | `ON`/`OFF`: LED 2 disabled (saved) |
| `<topic>/cmd/led3` | in | `ON`/`OFF`: LED 3 disabled (saved). Only when the board has an LED 3 pin and the LED type is "separate LEDs" |
| `<topic>/cmd/updcheck` | in | check GitHub for a new firmware (any payload) |
| `<topic>/cmd/update` | in | payload `INSTALL` (case-insensitive) installs the available release; refused (warning in log) when none or busy |
| `<topic>/update` | out | JSON for the HA update entity: `installed_version`, `latest_version` (= installed when no update), `title`, `release_summary`, `release_url` (only when the release has one), `in_progress`, `update_percentage` (null outside a download); on connect, every state publish, after checks, on state change and during download (max 1/s, on % change) |

Commands are ignored in flash mode; radio commands are refused when the sequence is missing for the UART role or busy (same checks as the web UI). Switch payloads also accept `true`/`false`/`1`/`0`. A switch command republishes `state` at once.

Infrared (`<topic>/ir/...`: send, learn, presets) has its own page: [IR.md](IR.md). So have Bluetooth sensors (`<topic>/ble/...`): [BLE.md](BLE.md).

## State JSON

`temp` (°C, null until measured), `cpu` (%), `heap` (free kB), `uptime` (s), `clients` (bridge TCP clients), `ip`, `link` (`eth`/`wifi`), `rssi` (dBm, null without Wi-Fi), `ver` (firmware), `radio` (e.g. `znp 20260101`, null if unknown), `night` (night mode enabled), `nightOn` (night window active now), `ledPwr`/`ledUsb` (LED disabled), `reconn` (MQTT reconnects since boot).

## Home Assistant discovery

Retained configs `<ha>/<component>/<deviceId>/<id>/config`, all under one device (`ids`=deviceId, manufacturer/model from the board, `sw`=firmware, `cu`=web UI). Published on connect once per boot and again when `<ha>/status` says `online` (HA restart).

- Sensors: Temperature, CPU load, Free heap, Uptime, Wi-Fi signal, IP address, Firmware, Radio firmware (diagnostic), Bridge clients.
- Buttons: Restart radio, Router rejoin, Enter bootloader (config), Restart ESP (config), Check for updates (config).
- Update: `update/<deviceId>/fw` (device_class firmware, state `<topic>/update`, command `<topic>/cmd/update`, payload_install `INSTALL`).
- Switches (config): Night mode, LED 1 off, LED 2 off, LED 3 off. LED 3 off (state key `led3`) exists only with an LED 3 pin and separate LEDs; otherwise an empty retained config removes it. The ids `ledpwr` / `ledusb` and the state keys `ledPwr` / `ledUsb` kept their old names (formerly "Power LED" / "USB LED"), so existing entities and automations keep working.

Note: HA keeps the entity ids of a previously registered `unique_id`; after an upgrade from the old two-sensor discovery delete the old entities (or republish an empty retained config) to get the new names.

## HOMEd Custom

On connect the gateway sends one `updateDevice` command to `<homed>/command/custom` (device id = lowercased device name, `real: true`, availability = `<topic>/status`, no pattern needed for `online`/`offline`). Expose types and option keys follow HOMEd `expose.json`; labels are in `options.<name>.title`.

| Expose | HOMEd type | State field | Control (`<topic>/cmd/...`) |
| --- | --- | --- | --- |
| `temperature` | sensor (°C) | `temp` | |
| `cpuLoad` (%), `freeHeap` (kB), `uptime` (s), `clients`, `rssi` (dBm, Wi-Fi only), `reconnects` | sensor | `cpu`, `heap`, `uptime`, `clients`, `rssi`, `reconn` | |
| `ipAddress`, `connection`, `firmware`, `radioFirmware` | sensor (text) | `ip`, `link`, `ver`, `radio` | |
| `nightActive` | binary | `nightOn` | |
| `nightMode`, `powerLedOff`, `usbLedOff`, `led3Off` | toggle (true/false) | `night`, `ledPwr`, `ledUsb`, `led3` | `night`, `ledpwr`, `ledusb`, `led3` |

`led3Off` follows the same condition as the HA switch. The titles are "LED 1 off" / "LED 2 off" / "LED 3 off".
| `restart`, `radioReset`, `radioBootloader`, `routerRejoin` | button | | `restart`, `rst`, `bsl`, `rejoin` |

Bindings are keyed by property name, so a HOMEd control (`<homed>/td/custom/<id>` `{"nightMode":true}`) is forwarded as `true`/`false` to the matching `cmd` topic.
