# Modules

**Settings → General → Modules** turns the optional parts of the gateway on and off. The side menu shows a module only while it is on. Opening the page of a module that is off (for example a bookmarked `/ble`) shows a notice with a link to this card.

The card is part of the General page: the page's single **Save** button stores the module choices together with the other General settings (the same reboot wait follows). In the side menu the module entries sit between two separators (after *Status*, before *UARTs*); when every module is off, only one separator is left.

| Module | Control | Takes effect | Menu entry shown when |
|---|---|---|---|
| Bluetooth (BLE) | mode *Off* / *Proxy* / *Read sensors* (`bleRole`; *Read sensors* only in builds with `CONFIG_XZG_BLE_PARSE`) | after the reboot that follows saving | `bleRole` > 0 |
| Zigbee coordinator | one selector: *Off* / each local UART / *TCP* (remote radio), plus `tcp://host:port` and the radio type for TCP | the coordinator restarts | the coordinator has a line (`zbOn`): a UART in local mode or TCP |
| Automations | engine switch (`on` of `automationCfg`, off by default) | at once, no reboot | the switch is on (`auEnbl`) |
| IR | no switch: on when an IR pin is assigned on the Hardware page | — | `irHw` |

A row is missing when the build has no such module (`-minimal` has no Zigbee; `auEnbl` is absent without automations).

## Bluetooth with Zigbee on boards without PSRAM

On a board without PSRAM (`espPsramHeapSize` = 0 in the root status) Bluetooth and the Zigbee coordinator together are **best effort**: nothing is blocked, but the gateway can run short of memory with many devices. When both are on (or chosen in Modules), a yellow notice is shown under the BLE selector in Modules and on the Bluetooth page. If the lowest free heap since boot (`espHeapMin`) is below 12 KB, the notice adds that value. Keep the number of devices small or turn one of the two modules off. Boards with PSRAM never show it. Devserver fixture: `mock-zigbee-nopsram`.

## Supported combinations (measured)

Measured in [#371](https://github.com/xyzroe/XZG/issues/371). Full table: [capacity](capacity/README.md).

| Board | Supported | Best effort (warning, nothing blocked) |
|---|---|---|
| ESP32 without PSRAM (4 MB) | Zigbee local coordinator (24 devices) + MQTT + 16 rules + IR 24; **or** radio TCP bridge + MQTT + Bluetooth (proxy with one Home Assistant client, or reading up to 8 sensors) | Zigbee local coordinator + Bluetooth |
| ESP32 with PSRAM | Zigbee 64 + rules 16 + BLE 32 + IR 24 | - |
| ESP32-S3 with PSRAM | everything, Zigbee 128 | - |

On a board without PSRAM with the bridge + MQTT + Bluetooth, the lowest free heap stays at 19-27 KB in normal use. Many browser clients re-loading every page at the same time can still take it down to a few KB (the UI keeps answering). See the open item in [TODO](TODO.md).

## Zigbee coordinator

The XZG coordinator stack drives a radio either on one of its own UARTs or as a **remote radio over TCP** (for example another gateway in bridge mode). Modules offers one selector with full freedom of choice:

- **Off** - no coordinator line.
- **UART 1 / UART 2** - every UART that has RX/TX pins in this build and board, labelled by its name; its pins (as on the Hardware page, e.g. `RX 16, TX 17`) are shown in the hint under the selector so the label stays readable on a phone (the same reason for the short *TCP* and *Z-Stack (TI)* labels). Shown only in firmware with the local coordinator (`zbAvail`). The **radio type** of a UART is its role (Z-Stack, EZSP, ZBOSS), set on the Hardware page; Modules has no radio type selector for a UART. If the chosen UART has no radio role (*raw*), a short notice links to the Hardware page and saving is blocked until a role is set there. Saving switches that UART to mode *Local coordinator* (also from *USB bridge*; the hint says so) and clears the TCP address.
- **TCP** (remote radio) - address `tcp://host:port` and radio type (`zbAdapter`, all five stacks). A UART that was the coordinator returns to mode *Network*; its TCP port, baud rate and role stay.

The UARTs page shows and changes the same state (mode *Local coordinator*); both pages read it from the firmware, so they always agree. Conflicts (pins missing, a raw role, two local UARTs) are rejected by the firmware with the same check as the UARTs page (`board_uart_modes_check`), the card then shows the error. Pins used by IR or other functions are already refused on the Hardware page, so a UART with pins is free for the radio. The Zigbee page keeps only the operating settings (baud rate, channel, device limit, TX power, network).

## HTTP

Modules uses the existing endpoints, nothing new is stored:

- `GET /api?action=1&param=root` (root status): `bleRole`, `zbOn`, `zbLine`, `irHw`, `auEnbl`.
- `POST /saveParams` with `pageId=12&bleRole=<0|1|2>` (BLE, reboots; sent last, after the General form itself).
- `GET /api?action=0&page=3` (UARTs page data: `uartNOn`, `uartNMode`, `uartNRole`, `zbAvail`) and `page=9` (Hardware: `NuartRx`, `NuartTx`) for the UART choices.
- `POST /saveParams` with `pageId=13&zbPort=<1|2>` for a local UART, `pageId=13&zbPort=3&zbUrl=tcp://...&zbAdapter=<n>` for TCP, `pageId=13&zbPort=0` to switch it off. A `restart` answer shows the same reboot wait as the UARTs page.
- `POST /api/automation/cfg` `{"on":true|false}` with the header `X-XZG: 1`.

Old settings and backups keep working: the stored keys did not change.
