# Infrared (IR)

The gateway sends and receives infrared codes and keeps named presets. A code is either **raw** (a list of times) or a **protocol** code (NEC, Samsung, Sony, RC5 ... with address and command, or the bytes of an air conditioner). Home Assistant (HA), HOMEd, the web page and your own scripts use the same commands. Component: [xzg_ir_component](https://github.com/xyzroe/xzg_ir_component).

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<ha>` = Home Assistant discovery prefix, `<homed>` = HOMEd prefix.

## Hardware
No supported board has IR parts today. You add them:

- **Transmitter:** a 940 nm IR LED with a series resistor, switched by a transistor or a logic-level MOSFET, with a pull-down at the base or gate. Never connect the LED directly to a GPIO.
- **Receiver:** a 38 kHz receiver module (for example TSOP48xx) on **3.3 V**.

Set the pins on **Settings → Hardware**, table *MISC*: *IR transmitter* and *IR receiver*, each with its active level (transmitter usually `HIGH`, receiver module `LOW`). You can set only one of the two. The device restarts after saving. A pin that is already in use, or that cannot do the job, is refused.

- GPIO 34-39 of the ESP32 are inputs only: good for the receiver, not for the transmitter.
- Avoid the strapping pins 0, 2, 5, 12 and 15 if you can. GPIO 12 at high level during a reset can stop the board from starting.
- The pins can be changed only on the web page, not over MQTT.

## Web page
**Integrations → IR**:

- **Infrared:** transmitter and receiver, state, counters and the last received or learned code, with its protocol and the matching preset if they are known, and *Copy*, *Send again* and *Save as preset*.
- **Presets:** send, edit, delete, create, export and import. *Capture* in the editor waits 30 s for a key of your remote. A recognised key is filled in as a protocol; choose *Raw (timings)* in *Protocol* to keep the times instead. *Code* always shows the code as JSON: copy it, or paste any code there (a received message, a preset, a list of timings) and the fields are filled in. *Send* tries the code without saving it. *Export* gives one file with all presets. *Import* adds its presets as new ones; a name that already exists is skipped and reported.
- **Settings:** see below. They work at once, without a restart.

The page works without MQTT, and presets can be edited without IR pins.

## Code format
The same format is used for sending, presets, export and import, over MQTT and HTTP. A code with `protocol` is a protocol code, any other is raw; a preset with both `protocol` and `timings` is refused (`badCode`).

### Raw
```json
{"timings":[9000,-4500,562,-1687,562],"modulation":38000,"times":1}
```
- `timings`: 1-1024 whole numbers in µs. Positive = LED on, negative = off. The first is positive, the signs alternate, each is at most 500000.
- `modulation`: carrier in Hz, 20000-60000, or 0 for no carrier. Default 38000.
- `times`: complete sends, 1-10, default 1. One request may take at most 5 s of air time.
- `repeat_count` (sent by HA) is ignored, because HA already puts the repeats into `timings`.

### Protocol
```json
{"protocol":"NEC","address":4,"command":8,"times":1}
{"protocol":"DaikinAc","data":"11DA2700C5...","times":1}
```
- `protocol`: a name from the lists `protocols` (with `address` and `command`) or `dataProtocols` (with `data`) of `GET /api/ir/status`.
- `address`, `command`: whole numbers (JSON has no hex; the web page also takes `0x..`).
- `data`: the bytes as hex, up to 64 (air conditioners). The gateway does not know what the bytes mean (temperature, mode).
- `times`: as above. Default 1, for `Sony`, `Sony15` and `Sony20` 3.
- `modulation` is ignored, the protocol sets the carrier.

### Received codes
A received code always has `timings` and `modulation`, so Home Assistant can use it. If the protocol is recognised, its fields are added; if a preset fits, also its id and name:
```json
{"timings":[9000,-4500,...],"modulation":38000,"protocol":"NEC","address":4,"command":8,"preset":3,"name":"TV power"}
```
- `"repeat":true` marks the short frame that a held NEC key repeats.
- `ir/send` accepts such a message as it is and sends its `timings`. To save it as a preset, keep either `timings` or the protocol fields.
- Air conditioners often send several parts with pauses. With the default *End of a code* (`irIdle`, 10 ms) the parts arrive one by one and a part can look like another protocol: set it to 32 ms, or use *Capture*, which joins the parts.
- Raw codes are compared with the raw presets with a tolerance. Presets are compared only while *Listen continuously* is on.

**A receiver module removes the carrier, so it cannot be measured.** Received codes get the value of the setting `irRxHz`. For a 36, 40 or 56 kHz remote correct it in the preset, otherwise the range is short.

## MQTT
| Topic | Dir | Content |
|---|---|---|
| `<topic>/ir/send` | in | a code |
| `<topic>/ir/cmd/<name>` | in | a command, see below |
| `<topic>/ir/received` | out | every received code; only learned ones while *Listen continuously* is off |
| `<topic>/ir/event` | out | result of each command |
| `<topic>/ir/status` | out, retained | state, counters, selected preset, limits |
| `<topic>/ir/presets` | out, retained | list of the presets without the timings |

Messages may be up to 8 KB; a longer one is answered with the error `tooLong`. **Retained commands are ignored**, otherwise a code would be sent again after every reconnect.

| `cmd/` | Payload | Effect |
|---|---|---|
| `run` | `3`, `{"id":3}` or `{"name":"TV power"}` | send a preset |
| `learn` | any, `false` stops | wait up to 30 s for a code |
| `save` | `{"name":"TV power","timings":[..],"modulation":38000}` | new preset |
| `save` | `{"id":3, ...}` | change a preset; missing fields stay as they are; `"last":true` takes the last received code: as a protocol code if it was recognised, with `"raw":true` as timings |
| `save` | anything that is no JSON object | the **learned** code into the selected preset, with the drafted name |
| `rename` | `{"id":3,"name":"TV on/off"}` | rename |
| `delete` | `{"id":3}`; no object or number = selected preset | delete |
| `get` | `{"id":3}` or `{"last":true}` | the full code on `<topic>/ir/event` |
| `select` | a preset name or `New preset` | target of save and delete |
| `name` | text | drafted name |
| `settings` | JSON with the keys below | change settings |

```text
<topic>/ir/event   {"event":"saved","id":3,"name":"TV power"}
<topic>/ir/event   {"event":"error","cmd":"save","reason":"noSpace"}
```

The same commands exist over HTTP: `POST /api/ir/<name>` and `POST /api/ir/send` with the same payload, `GET /api/ir/status`, `/presets`, `/preset?id=3`, `/preset?last=1`, `/settings`, `/export`. They need the web login if it is on.

### Settings
| Key | Default | Meaning |
|---|---|---|
| `irDuty` | 33 | carrier duty, 25-50 % |
| `irIdle` | 10 | silence that ends a code, 5-32 ms |
| `irJoin` | 100 | while learning, parts with a pause up to this are one code (air conditioners), 0-200 ms |
| `irMute` | 50 | *Receiver pause after sending*: the receiver is off while sending and this long after, 0-1000 ms, also while learning; 0 = never off, the gateway hears itself |
| `irRxHz` | 38000 | carrier written into received codes |
| `irRxPub` | off | *Listen continuously*. On: the receiver always runs and every code is published. Off: the receiver is stopped and runs only while learning |

**Listen continuously** is off by default: you only need it to react to remotes in HA, HOMEd or your scripts. Learning from the web page, MQTT, HA or HOMEd works in both cases: it starts the receiver and stops it after the code or after 30 s. Over MQTT: `<topic>/ir/cmd/settings` with `{"irRxPub":true}`. `listen` in `<topic>/ir/status` tells if the receiver runs now.

## Home Assistant
Discovery is switched on with the existing switch on the MQTT page. All entities belong to the device of the gateway.

- **IR transmitter / IR receiver** (the receiver only while *Listen continuously* is on; [MQTT Infrared](https://www.home-assistant.io/integrations/infrared.mqtt/)): need HA **2026.8** or newer. HA integrations that speak an infrared protocol use them. An older HA ignores them, everything else works there too.
- **One button for each preset.** Renaming a preset keeps its entity id and history.
- **IR preset**, **IR preset name**, **IR learn**, **IR save learned code**, **IR delete preset** (disabled by default) and **IR status**.

Teach a preset from HA: select `New preset` or an existing one, press *IR learn*, press the key of the remote, type a name if you want, press *IR save learned code*.

HA has no action to send a raw code through the infrared entity. Use a preset button or `mqtt.publish` to `<topic>/ir/send`. The receiver entity does not show codes that no integration knows; use an MQTT trigger on `<topic>/ir/received` (with *Listen continuously* on).

## HOMEd
With HOMEd discovery on, the gateway creates a separate device *`<name>` IR* in the Custom service (2.2.0 or newer) with a retained message on `<homed>/custom/ir_<device id>`:

- **IR code** with *Learn* and *Send*, a button for each preset, the preset list, *Save learned code*, *Delete preset* and the status.
- A preset name cannot be typed in HOMEd. Set it on the web page or over MQTT.
- Codes learned by a Tuya remote (TS1201) have another format and do not fit.

## Limits
| Flash | Presets | Space |
|---|---|---|
| 4 MB | 24 | 48 KB |
| 8 MB | 64 (48 without PSRAM) | 256 KB |
| 16 MB | 128 (48 without PSRAM) | 512 KB |

- Presets are stored in `/persist/ir`. They survive updates and a factory reset, but not a clean install with the `-full.bin` file.
- The backup on the Tools page contains the IR settings and pins, **not** the presets. Use *Export* for them.
- A classic ESP32 can receive codes of up to 384 timings without a pause. Longer ones can be sent, but not learned.
- Everyone with access to the MQTT broker can send codes and read the received ones.

## Build without protocols
`CONFIG_XZG_IR_PROTOCOLS` (default on) switches encoding and decoding of all protocols. To save flash, build with `CONFIG_XZG_IR_PROTOCOLS=n` in `sdkconfig.defaults`. Then both protocol lists are empty, the web page offers only raw timings, received codes have no protocol fields, and a protocol code is refused with `noProtocols`. Presets with a protocol stay in the list but cannot be sent. Raw codes work as before.

Measured with the variants `esp32-4mb` and `esp32-16mb` (same code in both):

| | `y` | `n` | Difference |
|---|---|---|---|
| Firmware file | 1794160 B | 1782752 B | 11408 B |
| Free in the app partition, 4 MB | 434064 B | 445472 B | 11408 B |
| IR component, flash | 32461 B | 22361 B | 10100 B |
| IR component, static RAM | 827 B | 823 B | 4 B |

## Errors
`badJson`, `badTimings`, `badCode` (unknown protocol, or fields that do not fit it), `noProtocols` (firmware built without protocols), `badName`, `badValue`, `nameUsed`, `notFound`, `noLast` (nothing learned or received), `busy`, `blocked` (web files or loader are being written, or a radio is being flashed; a check for updates does not block), `noTx`, `noRx` (no pin), `noSpace`, `noStorage`, `tooLong`, `timeout` (nothing received in 30 s), `noMem`, `unknownCmd`, `sendFailed`.
