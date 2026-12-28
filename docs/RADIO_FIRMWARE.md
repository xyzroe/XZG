# Radio firmware update

The gateway flashes its Zigbee / Thread radio itself: no PC, no USB adapter, no XZG-MT. The engines come from
[xzg_radio_component](https://github.com/xyzroe/xzg_radio_component) (`zb_flash.h`, `CONFIG_XZG_ZIGBEE_RADIO_FLASH`). They also work
in a build without the local coordinator: `tools/build_variant.sh <variant>-minimal` (`CONFIG_XZG_ZIGBEE=n`, `XZG_NO_COORDINATOR=1`)
fetches only xzg_radio_component; the full build also gets [xzg_zigbee_coordinator](https://github.com/xyzroe/xzg_zigbee_coordinator),
which pauses its transport (`zb_core_pause()`) while the radio is flashed.

| Radio | Bootloader | File |
|---|---|---|
| TI CC2652 / CC1352 (CC26x2 / CC13x2) | ROM BSL (backdoor pin DIO15) | Intel HEX `.hex` |
| Silicon Labs EFR32 Series 2 (MG21, MG24) | Gecko bootloader, entered over EZSP | `.gbl` |
| Espressif ESP32-H2 / C6 | ROM loader | `.bin` (merged at 0x0 or an app image) |

CC26x4 (CC2674 / CC1354) files are checked only, writing is not offered yet.

## Web UI

Page **UARTs**, card **Radio firmware** of each UART with a radio role. Sources:

- **Repository**: the [XZG-MT firmware list](https://github.com/xyzroe/XZG-MT/tree/fw_files) for the detected chip (type, board, version).
- **URL**: an `https://` link to a `.hex`, `.gbl` or `.bin`.
- **File**: a file from the computer.

The browser downloads the file, checks it (chip, flash size, EFR32 flash base, TI bootloader pin) and uploads it to the gateway, which checks
it again before anything is erased. **Flash anyway** accepts an unknown chip or board, never an image for another chip family or flash size
and never a TI image that would disable the bootloader. After a successful flash the gateway reads the radio again; the UART role and
baud follow the new firmware.

While a job runs the UART belongs to it: the TCP bridge takes no clients, MQTT is paused, a local coordinator is paused and resumed
afterwards (a coordinator image is required for that; router / Thread images need the UART in network mode). If the write fails after
the bootloader was entered, the radio stays in its bootloader and can be flashed again.

## API

All endpoints are behind the web login and the IP lists; POSTs need the header `X-Confirm: radio`.

| Request | Meaning |
|---|---|
| `GET /api/radiofw/status` | `{"state","pct","done","total","uart","msg","file":{...},"check":{...}}`; also pushed as SSE `radio_fw` |
| `POST /api/radiofw/upload?uart=N&pass=check\|write&kind=hex\|gbl\|bin&baud=B&force=0\|1[&crc=HEX]` | body = the file; `check` = dry run |
| `POST /api/radiofw/start?uart=N` | body `{"url","kind","type","chip","baud","force"}`: the gateway downloads over HTTPS itself (needs free RAM) |
| `POST /api/radiofw/abort` | stop the running job |

`409` = another job runs or the UART is busy; `403` = header missing.

## Removed: XZG-MT bridge and MT tab

The MT tab (XZG-MT in an iframe through the `/mt/*` proxy), the XZG-MT bridge emulation on port 8765 (`/mdns`, `/sc`, `/gl`, `/gpio`),
the WebSocket UART pipe `/connect`, the switch **XZG-MT bridge API** and the access-list service **WebSocket / XZG-MT** are gone; these
URLs now answer 404. Use the radio card above. The TCP serial bridge (port 6638 / 6639) is unchanged.
Saved settings of older versions load unchanged (the removed options are ignored).
