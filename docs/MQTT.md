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
| `<topic>/cmd/ledpwr` | in | `ON`/`OFF`: power LED disabled (saved) |
| `<topic>/cmd/ledusb` | in | `ON`/`OFF`: USB LED disabled (saved) |

Commands are ignored in flash mode; radio commands are refused when the sequence is missing for the UART role or busy (same checks as the web UI). Switch payloads also accept `true`/`false`/`1`/`0`. A switch command republishes `state` at once.

## State JSON

`temp` (°C, null until measured), `cpu` (%), `heap` (free kB), `uptime` (s), `clients` (bridge TCP clients), `ip`, `link` (`eth`/`wifi`), `rssi` (dBm, only when Wi-Fi is connected), `ver` (firmware), `radio` (e.g. `znp 20260101`, null if unknown), `night` (night mode enabled), `nightOn` (night window active now), `ledPwr`/`ledUsb` (LED disabled), `reconn` (MQTT reconnects since boot).

## Home Assistant discovery

Retained configs `<ha>/<component>/<deviceId>/<id>/config`, all under one device (`ids`=deviceId, manufacturer/model from the board, `sw`=firmware, `cu`=web UI). Published on connect once per boot and again when `<ha>/status` says `online` (HA restart).

- Sensors: Temperature, CPU load, Free heap, Uptime, Wi-Fi signal, IP address, Firmware, Radio firmware (diagnostic), Bridge clients.
- Buttons: Restart radio, Router rejoin, Enter bootloader (config), Restart ESP (config).
- Switches (config): Night mode, Power LED off, USB LED off.

Note: HA keeps the entity ids of a previously registered `unique_id`; after an upgrade from the old two-sensor discovery delete the old entities (or republish an empty retained config) to get the new names.

## HOMEd Custom

`<homed>/command/custom` `updateDevice` registers `temperature` plus switches `switch`..`switch_6` (Restart radio, Enter bootloader, Router rejoin, Restart ESP, Night mode, Power LED off, USB LED off) that publish to the `cmd/*` topics above.
