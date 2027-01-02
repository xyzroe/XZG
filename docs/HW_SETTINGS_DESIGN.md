# Hardware settings rework: LEDs, "Others" block, UART select (#420)

Design only, no code yet. File and line references are for `main` at 46091c5d.

## 1. Decisions in short

| Topic | Decision |
|---|---|
| UART select | The setting and the USB-dependent switching go away. On boards whose profile has the pin, the firmware holds it at the "radio to ESP" level (section 3) |
| LED names | LED 1 (today: power), LED 2 (today: mode), LED 3 (new). Stored JSON keys, form ids, MQTT topics and HA ids stay as they are |
| LED table | 11 events x (checkbox per LED + one pattern). In RGB mode the same three bits are the colour. One byte per event |
| RGB hardware | Three GPIOs. No addressable LED now; format version 2 is the way to add it |
| Storage | New NVS blob `ledCfg`, 15 bytes, with a version byte. Nothing has to be migrated: no blob = today's behaviour |
| Where in the UI | Pins and LED type: Hardware page, block "Others". Event table: the existing LED card on the General page, applied without a restart |
| Brightness | Not in the first version; a header byte is reserved (section 4.6) |
| Find device | New button: all LEDs blink for 10 s, also at night or when switched off |

## 2. Inventory: what exists today

### LED behaviour

| What | Where |
|---|---|
| State machine, 20 ms task `leds` (3072 B stack, only if an LED pin is set) | `main/per.c:76-109`, created at `:223` |
| Patterns | `main/utils/logic.h:11-22` (enum), `:45-62` (`led_level()`); the identify pattern 500/500 ms is in `per.c:90-98` |
| LED 1: no TCP client = `BLINK_1Hz` (800 on / 200 off), 1+ clients = on | `per.c:69-74`, `:195`, called from `uarts.c:177-182` |
| LED 2: a UART in USB mode = on, else off | `per.c:171`, `:197` |
| LED 2: button held 3 s = `FLASH_1Hz`, held 5 s = `FLASH_3Hz` until release | `per.c:144-154` |
| Manual: toggle and identify (`/api?action=8&cmd=6&led=0..1&act=0..8`) | `api.c:1092-1103`; web `functions.js:251-278`, `general.html:93-115`, `tools.html:60-66` |
| "Full disable" per LED, `disableLedPwr` / `disableLedUSB` in `system-config` | `per.c:53-57`, `config.c:148,260`, `api.c:1638-1644` |
| Night mode: all LEDs off in a time window | `timesync.c:102-119` -> `per.c:59-67` |
| Button click: all LEDs off/on until the next restart | `per.c:160-164` |

Night mode, click-off and "full disable" also hide the button feedback and identify. A manual toggle on LED 1 lasts until the
number of clients changes, on LED 2 until the button is released.

### Interfaces

| What | Where |
|---|---|
| Pins and polarity | `config.h:189-208` (`MistConfig`), `pins.c:35-41`, `board.c:107-111`, `:170` |
| Hardware page API (flat keys) | `api.c:718-723`, `:806-811`, check/save `:1684-1712` |
| Hardware page | `hardware.html:15` (table "MISC"), `functions.js:2719-2770` (`boardToForm`) |
| General page flags `hwLedPwrIs`, `hwLedUsbIs`, `hwBtnIs` | `api.c:875-876`, `functions.js:520`, set in `per.c:191-193` |
| Root JSON `ledPwrOn`, `ledModeOn`, `nightActive` | `api.c:581-585` (used by `new-dash`, not by the current UI) |
| SSE `night`, `leds` | `per.c:65`, `:163` (the web UI does not listen) |
| MQTT commands `night`, `ledpwr`, `ledusb`; state `night`, `nightOn`, `ledPwr`, `ledUsb` | `mqtt.c:405-428`, `:658-661` |
| HA switches `night`, `ledpwr`, `ledusb`; HOMEd `nightMode`, `powerLedOff`, `usbLedOff` | `mqtt.c:190-192`, `:776-778` |
| Automations | No LED action or trigger exists |
| Button: click, hold 3 s (USB/network), hold 5 s (radio bootloader), 2 s at boot (factory reset) | `per.c:113-173`, `:205-220`, `logic.h:32-41` |
| IR pins `irTx`, `irRx` + polarity; 1-Wire; ESP temperature offset | `pins.c:39-41`, `hardware.html:15`, `api.c:810-819` |
| Backup / restore: walks the groups of `settings.c`, every blob is JSON text | `backup.c:27-35`, `:113-127` |
| Factory reset: `nvs_flash_erase()` | `per.c:215`, `api.c:1104` |
| Legacy import writes `uartSel`, `ledMode`, `ledPwr` and compares them with `boards.json` to find the board | `tools/bridge/main/legacy_import.c:317-322`, `legacy_boards.c:23` |

### Boards (`websrc/boards/boards.json`, 24 profiles)

- LED 1 and LED 2: UZG-01, SLZB-06, CZC-1.0, HG POE Plus, WGNETZG (GPIO 14/12), ZG-806Z (2/21, active low),
  ZB-GW03-V1.2 (14/15, active low), Sonoff Dongle-M, Inswift ETH-52P and ETH-MG (14/2, RGB with LED 3 on 4), Sonoff Dongle-MP10 (11/12, RGB with LED 3 on 10). Only LED 1: SmartAll ZgwMix (13).
- `uartSel`: UZG-01, CZC-1.0, HG POE Plus, WGNETZG (GPIO 33), SLZB-06 (GPIO 4). All have `uartSelPlr` 1.
- Inswift ETH-52P / ETH-MG and Sonoff Dongle-M have one RGB LED: green GPIO 14, blue GPIO 2, red GPIO 4 (`ledRgb` 1; #388 and the
  official Sonoff ESPHome config). Sonoff Dongle-MP10: green 11, blue 12, red 10.
- No profile names an addressable LED, and the firmware has no WS2812 or LEDC code.

## 3. UART select

Today `main.c:85-95` drives the pin once at boot: active level when a UART is in USB mode, else the opposite.
The USB mode itself is a software bridge (`uarts.c:452`, `:509-518`): the ESP copies bytes between the radio UART and UART0.
For that the radio must stay connected to the ESP, so switching the mux to USB works against the bridge. This confirms the
owner's point.

**The pin cannot simply be left floating.** The legacy firmware drives it LOW at boot with the comment "enable zigbee serial on
LAN" (tag 20240504, `src/main.cpp:706-712`). If the board has no pull-down, an undriven pin can cut the radio off. We have
no board with this mux on the test bench and no schematic here, so this is a risk, not a measured fault.

Design:

- Removed: both form rows, the words "UART select" in the UI and i18n, the dependency on the USB mode.
- Kept: the keys `misc.uartSel` / `uartSelPlr` in `boards.json`, in `hw-config` and in the struct. `main.c` drives the pin to
  `!uartSelPlr` always. On boards without the key nothing happens.
- The page carries the two values as hidden inputs (`mistUartSel`, `mistUartSelPlr`), so choosing another board clears them.
- No lock-in: when the user gives this GPIO to another function, `hw_from_form()` sets `uartSelPin` to -1. The pin is left out of
  the `used` list of `pins_check_json()`, so the GPIO stays selectable. The flash/PSRAM check still covers it.

## 4. LEDs

### 4.1 Hardware

`misc` of a board profile and of `hw-config`:

| Key | Meaning | Form id |
|---|---|---|
| `ledPwr`, `ledPwrPlr` | LED 1; green in RGB mode | `mistLedPwr`, `mistLedPwrPlr` |
| `ledMode`, `ledModePlr` | LED 2; blue in RGB mode | `mistLedMode`, `mistLedModePlr` |
| `led3`, `led3Plr` (new, default -1 / 1) | LED 3; red in RGB mode | `mistLed3`, `mistLed3Plr` |
| `ledRgb` (new, 0/1, default 0) | The three LEDs are one RGB LED | `mistLedRgb` |

The old keys stay although the names changed: old presets, backups, the legacy import and an older firmware all keep working
without an alias layer. Only the visible names and the names in the pin check (`pins.c`) change.

Green, blue, red is the order of the Inswift boards, where LED 1 is green and LED 2 is blue. Other boards choose the pins accordingly.
A common-anode LED is polarity LOW on all three pins.

**Why not WS2812 now.** The only boards with known three-colour wiring use plain GPIOs. An addressable LED would need a driver
and an RMT TX channel, which the IR component also takes (`driver/ir_rmt.c`), for hardware none of our profiles names.
If a board needs it: blob version 2 and a third value of `ledRgb`. The event table stays the same.

Presets: add `led3: 4` to both Inswift boards (source #388, untested on hardware). Update 2027-01-02 (#420 follow-ups): these presets now set `ledRgb` 1.

### 4.2 Events

The id is the position in the blob and is append-only. The priority is a separate constant table in the firmware.

| Id | Priority | Event | Source |
|---|---|---|---|
| 4 | 1 (highest) | Button held 5 s (radio bootloader) | `btn_task` |
| 3 | 2 | Button held 3 s (USB/network switch) | `btn_task` |
| 5 | 3 | Update or radio flashing | `radio_flash_busy(-1)`, new `fwu_downloading()` |
| 6 | 4 | No network | `!vars.connectedEther && !vars.connectedWifi` |
| 7 | 5 | Access point on | `vars.apStarted` |
| 8 | 6 | Zigbee pairing open | `zb_core_permit_left() > 0` (after `zb_core_ready()`) |
| 2 | 7 | USB mode | `board_uart_with_mode(USB)`, read once at start as today |
| 1 | 8 | Network client connected | `per_socket_clients()` |
| 9 | 9 | MQTT connected | `vars.mqttConn` |
| 10 | 10 | VPN connected | `vars.vpnWgConnect` |
| 0 | 11 (lowest) | Powered on (nothing else active) | always |

The sources are existing flags read by the LED task about every 200 ms. They must be plain reads: no lock, no JSON
(`zigbee_root_status()` and `fwu_status()` are too heavy). Button and client events act at once. An event of a module that
is not in the build is never active and its row is not shown.

Left out: "coordinator running" (no cheap getter in the component), UART traffic, WPS (the firmware has none).
While the loader runs, no LED logic runs; that is the same as today.

### 4.3 Patterns

| Id | Pattern | Existing mode |
|---|---|---|
| 0 | Off (keeps the LED dark, lower rows do not show) | `LED_OFF` |
| 1 | On | `LED_ON` |
| 2 | Slow blink, mostly on | `LED_BLINK_1Hz` |
| 3 | Slow flash, mostly off | `LED_FLASH_1Hz` |
| 4 | Fast blink, mostly on | `LED_BLINK_3Hz` |
| 5 | Fast flash, mostly off | `LED_FLASH_3Hz` |

### 4.4 Rules

1. **Independent mode:** for each LED the active event with the highest priority *that has this LED ticked* wins. No such event = off.
2. **RGB mode:** for the whole lamp the active event with the highest priority that has a colour wins. All three channels run in phase.
3. An event without a tick / colour is ignored.
4. A pattern starts from its beginning when the winning event of the LED changes.
5. Above the table, strongest first: Find device (10 s) -> night mode, button click-off -> disable switch of the LED -> identify (5 s) -> manual toggle -> table.
6. A manual toggle ends when the winning event changes. It also ends on every client count change for LEDs with a tick in the client
   row, and on button release for LEDs with a tick in a button row. With the defaults this is exactly today's behaviour.
7. RGB mode: the disable switch, toggle and identify of LED 1 act on the whole lamp; those of LED 2 and 3 are ignored and hidden.

### 4.5 Defaults

Row byte = `leds | pattern << 3`; bit 0 = LED 1 / green, bit 1 = LED 2 / blue, bit 2 = LED 3 / red.

| Id | Event | Independent | Byte | RGB | Byte |
|---|---|---|---|---|---|
| 0 | Powered on | LED 1, slow blink | `11` | green, slow blink | `11` |
| 1 | Client connected | LED 1, on | `09` | green, on | `09` |
| 2 | USB mode | LED 2, on | `0a` | blue, on | `0a` |
| 3 | Button 3 s | LED 2, slow flash | `1a` | yellow, slow flash | `1d` |
| 4 | Button 5 s | LED 2, fast flash | `2a` | red, fast flash | `2c` |
| 5 | Update / flashing | not used | `08` | magenta, fast flash | `2e` |
| 6 | No network | not used | `08` | red, slow flash | `1c` |
| 7 | Access point | not used | `08` | blue, slow flash | `1a` |
| 8 | Pairing | not used | `08` | cyan, slow flash | `1b` |
| 9 | MQTT connected | not used | `08` | not used | `08` |
| 10 | VPN connected | not used | `08` | not used | `08` |

Independent: `11090a1a2a080808080808`. RGB: `11090a1d2c2e1c1a1b0808`.
The independent column is today's behaviour. RGB mode is new, so it may show more. An unused row holds "on", so that one tick is enough.

### 4.6 Brightness and free colours

The owner's example (the SONOFF web console) has colour and brightness per state. Our table gives state, pattern and seven
colours by switching GPIOs. Brightness and mixed colours need PWM on up to three LEDC channels. LEDC is not in the image
today, so it costs flash and a second drive path, mainly for boards where night mode already covers "too bright".
Byte 3 of the blob is reserved for one brightness value for all LEDs, so it can follow without a new format. Flash and RAM cost
must be measured before that decision.

## 5. Storage

NVS namespace `storage`, key `ledCfg`, blob:

| Byte | Content |
|---|---|
| 0 | Version = 1 |
| 1 | Bit 0 = table made for RGB mode; other bits 0 |
| 2 | Number of rows n, 1-32 (now 11) |
| 3 | Reserved, 0 (brightness, 0 = full) |
| 4 .. 4+n-1 | Row bytes: bits 0-2 LEDs, 3-6 pattern, bit 7 = 0 |

- **Size:** 15 bytes. NVS checks its own CRC, so there is none in the blob.
- **Validation on load:** size must be 4+n and the version 1, else all defaults plus one warning in the log. The stored blob is not
  overwritten until the user saves. A row with bit 7 or an unknown pattern gets its default.
- **Mode mismatch:** if bit 0 differs from `misc.ledRgb`, the defaults of the current mode are used. So choosing an RGB board or
  changing the type always gives a sensible table.
- **Newer firmware, older blob (n smaller):** missing rows are "not used", so an update never changes what the LEDs do.
- **Older firmware of this format, newer blob (n larger):** extra rows are ignored and are lost on the next save.
- **Migration:** none needed. The fixed functions were never stored, and the disable switches stay in `system-config`.
- **Downgrade to a firmware without this feature:** it ignores `ledCfg`, `led3` and `ledRgb`; LED 1 and LED 2 work as before. If it
  saves the hardware page, `led3` and `ledRgb` are lost.
- **Factory reset:** the NVS is erased, so the defaults return. No change.

**Backup.** `settings.c` stays the only table of groups. Each row gets two functions, "read as JSON" and "write from JSON";
the JSON groups use `loadJsonFromNvs()` / `saveJsonToNvs()` as now, `ledCfg` converts. `backup.c` calls these instead of the NVS
helpers. In the file: `"ledCfg":{"v":1,"rgb":0,"rows":"1109..."}`. An old backup has no `ledCfg`: erased = defaults, as for
every group. An older firmware skips the unknown group.

`system-config` gets one key, `disableLed3`, next to the two existing ones.

## 6. API

| Request | Change |
|---|---|
| `GET /api?action=0&page=9` / save page 9 | New `mistLed3`, `mistLed3Plr`, `mistLedRgb`. All old ids stay. Save restarts as today |
| `GET` page 1 (General) | New `hwLed3Is`, `ledRgb`, `disableLed3`, `ledTbl` (hex, 2 digits per row), `ledTblDef` (defaults of the current mode), `ledEvs` (bit mask of events this build has) |
| Save page 1 | `ledTbl` optional. Hex, at most the known number of rows, every row valid, else 400 and nothing of the page is saved. Applied at once. A form without `ledTbl` keeps the table |
| `cmd=6` | `led` 0-2; `led=all&act=3` = Find device. Numbers of `act` stay |
| Root JSON | New `led3On` when the pin is set |

**MQTT / HA / HOMEd.** Topics `cmd/ledpwr`, `cmd/ledusb`, the state keys and the entity ids (`uniq_id`) stay, so entities and
automations survive. Only the display names change to "LED 1 off" and "LED 2 off". A `led3` switch (`cmd/led3`, state `led3`, HOMEd
`led3Off`) is published only when the LED 3 pin is set and the type is independent; otherwise an empty retained config removes
the HA one. Today's two switches are published on every board; that is not changed here. No entity for Find device and no
automation action in this issue.

## 7. Web UI

### Hardware page, block "Others" (replaces "Buttons, LEDs, sensors")

```text
+- Others ------------------------------------------+
|                     Button                        |
|  Button                 [ 35            v]        |
|  Active level           [ HIGH          v]        |
|                     LEDs                          |
|  Type                   [ Separate LEDs v]        |   Separate LEDs / One RGB LED
|  LED 1                  [ 14 v] [ HIGH  v]        |   RGB: LED 1 (green)
|  LED 2                  [ 12 v] [ HIGH  v]        |   RGB: LED 2 (blue)
|  LED 3                  [ None v] [ HIGH v]       |   RGB: LED 3 (red)
|  What each LED shows: General settings >          |
|                  Temperatures                     |
|  ESP temperature offset [ 0              ]        |
|  1-Wire (DS18B20)       [ None          v]        |
|                    Infrared                       |
|  IR transmitter         [ None v] [ HIGH v]       |
|  IR receiver            [ None v] [ LOW  v]       |
+---------------------------------------------------+
```

One card with four section headers, in the style of the other tables. Element ids and the pin check stay. There is exactly one button.

### General page, LED card

```text
+- LEDs --------------------------------------------------------+
|  Event                  LED 1  LED 2  LED 3   Pattern         |
|  Button held 5 s         [ ]    [x]    [ ]    [Fast flash v]  |
|  Button held 3 s         [ ]    [x]    [ ]    [Slow flash v]  |
|  Update / flashing       [ ]    [ ]    [ ]    [On         v]  |
|  No network              [ ]    [ ]    [ ]    [On         v]  |
|  Access point on         [ ]    [ ]    [ ]    [On         v]  |
|  Zigbee pairing open     [ ]    [ ]    [ ]    [On         v]  |
|  USB mode                [ ]    [x]    [ ]    [On         v]  |
|  Client connected        [x]    [ ]    [ ]    [On         v]  |
|  MQTT connected          [ ]    [ ]    [ ]    [On         v]  |
|  VPN connected           [ ]    [ ]    [ ]    [On         v]  |
|  Powered on              [x]    [ ]    [ ]    [Slow blink v]  |
|  If several events are active, the upper row wins.            |
|  [Defaults]  [Find device]                                    |
|---------------------------------------------------------------|
|  Full disable:  [ ] LED 1 (i)  [ ] LED 2 (i)  [ ] LED 3 (i)   |
|  Night mode:    [o] from 22:00 to 07:00                       |
+---------------------------------------------------------------+
RGB type: the three LED columns become one "Colour" column:
|  No network              [(#) Red v]          [Slow flash v]  |   None / green / blue / cyan / red / yellow / magenta / white
```

- Columns of LEDs without a pin are hidden; a card without any LED is hidden as today. Rows are sorted by priority.
- The form sends one hidden input `ledTbl`; the controls themselves have no `name`. "Defaults" fills the table, the user still saves.
- Tools page: toggle buttons "LED 1/2/3", each only when its pin exists (today the power button always shows).
- On a phone the table must not scroll sideways at 360 px.
- i18n: **new** keys for the new texts (`p.hw.oth`, `p.hw.led1..3`, `p.ge.led.ev.*`, `p.ge.led.pt.*`, `p.ge.led.col.*`, ...). Unused keys
  (`p.hw.misc`, `p.hw.ledp`, `p.hw.ledm`, `p.hw.usel`, `p.ge.led.pwr`, ...) are removed from all 14 files after a grep. Then
  `python3 tools/i18n_sync.py fill .` and `check --complete .`.

## 8. Flash and RAM budget

Estimates, to be measured by WP4 and the tester:

| | Limit | Why it should fit |
|---|---|---|
| Internal RAM, static | +128 B | 11 rows, 3 LED states, two timers |
| Heap | +0 B | No new task, same 3072 B stack, no JSON in the LED task. Boards without LEDs still have no task |
| App | +4 KB | The last local esp32-4mb build is 1,986,592 B of 2,228,224 B |
| LittleFS | +3 KB gzip | One table, about 30 strings |

The stack high-water mark of `leds` must stay above 800 B free. See #371 for why the heap line is zero.

## 9. Work packages

Every PR is based on `main`, none is stacked. Nobody edits `VERSION`.

| WP | Content | Files (only these) | Start |
|---|---|---|---|
| 1. Hardware profile | New fields `led3Pin`, `led3Plr`, `ledRgb`; existing struct fields keep their names. Pin names "LED 1..3". UART select per section 3. Inswift presets | `main/config.h` (only `MistConfig`), `main/pins.c`, `main/board.c`, `main/board.h`, `main/main.c`, `main/api.c` (only `hw_to_flat`, `hw_from_form`), `websrc/boards/boards.json`, `tools/test/board_pins_test.c` | now |
| 2. LED logic | Pure header: row codec, defaults, blob and hex parse/print, priority, winner for both modes. No ESP-IDF | new `main/utils/led_logic.h`, new `tools/test/led_logic_test.c` | now, parallel to 1 and 3 |
| 3. Web | Both pages, Tools buttons, i18n, mocks and fixtures. Develop with the dev server and a mock | `websrc/html/{hardware,general,tools}.html`, `websrc/js/functions.js`, `websrc/css/*`, `websrc/json/*`, `tools/web/mock-fixtures.json`, `tools/screenshots/make_fixtures.py` + fixtures | now; **merge after 4** |
| 4. Firmware | LED engine with the events, Find device, group `ledCfg`, backup hooks, page 1 API, `cmd=6`, `disableLed3`, MQTT/HA/HOMEd | `main/per.{c,h}`, `main/settings.{c,h}`, `main/backup.c`, `main/api.c`, `main/config.{c,h}`, `main/const/keys.{c,h}`, `main/mqtt.c`, `main/fwupdate.{c,h}` (`fwu_downloading()`), `main/zigbee_glue.{c,h}` (pairing getter), `tools/test/restore_test.{c,sh}` | after 1 and 2 are merged |
| 5. Docs | MQTT names, AGENTS.md (LEDs, `ledCfg`), README LED note, TODO | `docs/MQTT.md`, `AGENTS.md`, `README.md`, `docs/TODO.md` | after 3 and 4 |

1, 2 and 3 share no file. `main/api.c` and `main/config.h` are touched by 1 and then by 4, in that order. Merge order: 1 and 2, then 4, 3, 5.
Until 3 is merged the old page works with the new firmware, because all old ids stay. It sends no `ledRgb`, so that value is kept.

Notes for WP 4:

- `restore_test.sh` checks that settings are written only through `settings.c` and reads its rows with a regular expression: keep `ledCfg`
  in the same `GROUPS` table.
- The LED task reads the table while the web server replaces it: copy the whole table under the existing `s_mux`.
- The task is created when any of the three pins is set.

## 10. Acceptance tests

Test devices: see the device list of the test bench. Write down the settings before the test and restore them after it.

### Host

1. `led_logic_test`: every default byte of 4.5; encode/decode round trip; bad version, size, row count, pattern, bit 7; n smaller and larger than 11; mode mismatch; bad hex.
2. Same test: today's behaviour. All combinations of client, USB, button 3 s and 5 s give the same mode per LED as the old code.
3. Same test: priority for both modes, all events active together.
4. `board_pins_test.sh`: every profile of `boards.json` loads and round-trips; a `hw-config` with the old keys only; the `uartSel` GPIO reused by another function.
5. `restore_test.sh`: backup with `ledCfg`, old backup without it, damaged `ledCfg`. `logic_test` and `i18n_sync.py check --complete .` pass.

### Hardware

6. `.86` ZB-GW03 (two LEDs, active low, network only) and `.82` Sonoff (Dongle-M profile): update without any settings change; LED 1 blinks, and is
   steady while a TCP client is connected. Compare `ledPwrOn` / `ledModeOn` of the root JSON, sampled fast, before and after the update.
7. Any board with a spare GPIO (`.87` has no LEDs): set LED 3, tick one event after another, trigger it (client, AP, pairing, MQTT stop, VPN, radio flash). Read `led3On`.
8. RGB type on three spare GPIOs: the table changes to the RGB defaults, all channels in phase; back to separate LEDs gives the defaults of 4.5.
9. Night mode, full disable, MQTT `ledpwr` / `ledusb`, Find device at night and with the LEDs disabled.
10. HA test broker: no new or duplicate entity after the update, `uniq_id` unchanged; LED 3 switch appears with the pin and goes away without it.
11. Save the table: no restart. `ledTbl` with a bad value: 400, nothing changed. Save the General form without `ledTbl`: table kept.
12. Backup, factory reset, restore: the table is back. Downgrade to the last release and back: the table is still there.
13. `.87`: free heap and largest block against `main` with the same settings; stack high-water mark of `leds` on a board with LEDs; size of app and LittleFS.
14. Web at 360 px and desktop width, light and dark, in English and the longest translation; choose a mux board in the list, then another one: the hidden values follow.

### Needs a person or hardware we do not have

- Real colours and blink patterns by eye, and the button (click, 3 s, 5 s): somebody next to the board.
- Boards with the UART mux (UZG-01, CZC-1.0, HG POE Plus, WGNETZG, SLZB-06): a user test, in network **and** USB mode.
- LED 3 of the Inswift boards; the GPIO of the third Sonoff LED.

## 11. Questions for the owner

Work goes on with the default if there is no answer.

| # | Question | Default |
|---|---|---|
| 1 | UART select: may the firmware still hold the pin at the "radio to ESP" level on the five boards that have the mux, without any setting? Or is it safe to leave the pin floating there? | Hold it; remove everything visible |
| 2 | Event table on the General page (next to night mode, no restart), pins on the Hardware page? | Yes |
| 3 | One pattern per event for all its LEDs, not one per LED? | Yes, keeps the table simple |
| 4 | Brightness control like in the SONOFF console? | Later, after measuring the cost |
| 5 | RGB as three GPIOs only, no WS2812? | Yes |
| 6 | Which GPIO is the third LED of the Sonoff Dongle-M / Max? | Not added to the preset |
| 7 | Find device also as a Home Assistant button? | No, web only |
