# Infrared (IR)

The gateway sends and receives infrared codes, keeps them by name and makes devices of them: a remote, an air conditioner, a fan or a lamp. A code is either **raw** (a list of times) or a **protocol** code (NEC, Samsung, Sony, RC5 ... with address and command, or the bytes of an air conditioner). Home Assistant (HA), HOMEd, the web page and your own scripts use the same commands. Component: [xzg_ir_component](https://github.com/xyzroe/xzg_ir_component).

`<topic>` = MQTT base topic from the MQTT page (default `XZG`), `<ha>` = Home Assistant discovery prefix, `<homed>` = HOMEd prefix.

## Hardware
No supported board has IR parts today. You add them:

- **Transmitter:** a 940 nm IR LED with a series resistor, switched by a transistor or a logic-level MOSFET, with a pull-down at the base or gate. Never connect the LED directly to a GPIO.
- **Receiver:** a 38 kHz receiver module (for example TSOP48xx) on **3.3 V**.

Set the pins on **Settings → Hardware**, table *MISC*: *IR transmitter* and *IR receiver*, each with its active level (transmitter usually `HIGH`, receiver module `LOW`). You can set only one of the two. The device restarts after saving. A pin that is already in use, or that cannot do the job, is refused.

- GPIO 34-39 of the ESP32 are inputs only: good for the receiver, not for the transmitter.
- Avoid the strapping pins 0, 2, 5, 12 and 15 if you can. GPIO 12 at high level during a reset can stop the board from starting.
- The pins can be changed only on the web page, not over MQTT.
- The root status `GET /api/status` has `irHw`: `true` when at least one of the two pins is set.

## Web page
**IR** in the menu, below Zigbee, shown once an IR pin is assigned on the Hardware page ([MODULES.md](MODULES.md)). The icon in the status bar shows whether the gateway is learning, sending or had an error.

- **Devices:** a card for each device with its main controls. A click on the card opens the device: *Control* has all keys or the whole air conditioner, *Settings* changes it.
- **Codes:** the stored codes (presets) and the devices that use them. Send, edit, delete, create, export and import. *Export* gives one file with all codes, **not** the devices. *Import* adds its codes as new ones; a name that already exists is skipped and reported.
- **Receiver:** transmitter, receiver, counters, free space, and the last received code with *Copy*, *Send again*, *Save the code* and *Create a device*.
- **Settings:** see below. They work at once, without a restart.

The page works without MQTT, and devices and codes can be edited without IR pins.

### Add a device
*Add device* waits 30 s for a key of the real remote: press its **power** key. The code decides what is offered, and you can choose something else:

| Received | Offered |
|---|---|
| code of an air conditioner whose model is known (33 models: [list](https://github.com/xyzroe/xzg_ir_component/blob/main/docs/IR_AC.md)) | **Air conditioner**, ready to use: the gateway makes the commands itself |
| other air conditioner, or a long unknown code | **Air conditioner** without a model: learn each state you need |
| anything else | **Remote**, the code is on its power key |

Without a receiver choose the kind yourself and enter the codes.

- **Remote:** choose a *Layout* (universal, TV, set-top box, audio, projector, LED strip, own keys only). Dashed keys have no code yet. Choose a key, then *Learn*, or use *Learn the missing keys one by one*. *+ Key* adds an own key with a name and an icon. *Control* shows only the keys with a code.
- **Free layout:** keeps the learned keys in the order of the old layout, without gaps. Choose a key, then ◀ ▶ moves it, *Remove* deletes it (template keys too). *+ Key* adds an own key or, from its list, a template key (power, vol_up, ...) with its icon. The order is the order of `keys[]`, so the gateway keeps it as is.
- **Air conditioner with a model:** nothing to learn. Another model can be chosen from the list; *beta* models were never checked against a real unit. *Scanned code* gives the details that the model does not know, so scan with timer, sleep and turbo **off**. The codes of Panasonic and Hitachi are too long for the receiver of a classic ESP32 (*too long*): choose the model from the list.
- **Air conditioner without a model:** each state (mode, temperature, fan, swing) is one code. Set the remote so that its display shows the state, then learn it. *+ State* proposes the next temperature. Only learned states can be sent.
- **Fan:** power (or off), speeds without gaps, oscillation, and own keys.
- **Lamp:** power (or on and off); brightness and colour temperature are optional, each with its number of steps (2..16) and either up and down keys or one key that cycles. Only one cycling key with more than 2 steps asks which way a press goes. The gateway presses as often as needed to reach the chosen step; a step also switches the lamp on.
- *Room temperature in Home Assistant* (air conditioner): any MQTT topic, only shown by HA.

### Code of a key
*Type* is one list: *Raw (timings)*, all protocols, and the stored codes. *Code* below always shows the same code as JSON: copy it, or paste any code there (a received message, a preset, a list of timings) and the fields are filled in. *Send* tries the code without saving it. A recognised key is filled in as a protocol; choose *Raw (timings)* to keep the times instead.

Protocol codes are stored in the device. Raw codes are stored in *Codes* as `<device> <key>` when the device is saved.

**The state of an air conditioner, a fan or a lamp is assumed:** it is what was sent last. With *Listen continuously* on, an air conditioner with a model also follows its real remote, if its code arrives in one piece (see `irIdle` below; not Daikin, Panasonic, Hitachi). In the dialog of a fan or a lamp, *Only correct the state, send nothing* makes the controls fix the assumed state when the real device went its own way.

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
- `data`: the bytes as hex, up to 64 (air conditioners). What the bytes mean is only known for the air conditioner models.
- `times`: as above. Default 1, for `Sony`, `Sony15` and `Sony20` 3.
- `modulation` is ignored, the protocol sets the carrier.

### Received codes
A received code always has `timings` and `modulation`, so Home Assistant can use it. If the protocol is recognised, its fields are added; if a preset fits, also its id and name:
```json
{"timings":[9000,-4500,...],"modulation":38000,"protocol":"NEC","address":4,"command":8,"preset":3,"name":"TV power"}
```
- `"repeat":true` marks the short frame that a held NEC key repeats.
- `ir/send` accepts such a message as it is and sends its `timings`. To save it as a preset, keep either `timings` or the protocol fields.
- Air conditioners often send several parts with pauses. With the default *End of a code* (`irIdle`, 10 ms) they arrive one by one while listening, and a part can look like another protocol. Learning joins the parts. For Gree set `irIdle` to 25. It is not the default because Mitsubishi codes then get too long for a classic ESP32 and are lost.
- Raw codes are compared with the raw presets with a tolerance. Presets are compared only while *Listen continuously* is on.

**A receiver module removes the carrier, so it cannot be measured.** Received codes get the value of the setting `irRxHz`. For a 36, 40 or 56 kHz remote correct it in the preset, otherwise the range is short.

## MQTT
| Topic | Dir | Content |
|---|---|---|
| `<topic>/ir/send` | in | a code |
| `<topic>/ir/cmd/<name>` | in | a command, see below |
| `<topic>/ir/received` | out | every received code; only learned ones while *Listen continuously* is off |
| `<topic>/ir/event` | out | result of each command |
| `<topic>/ir/status` | out, retained | state, counters, limits |
| `<topic>/ir/presets` | out, retained | list of the presets without the timings |
| `<topic>/ir/devices` | out, retained | list of the devices: `id`, `kind`, `name`, and the ids of the keys |
| `<topic>/ir/dev/<id>/press` | in | id of a key: `vol_up` |
| `<topic>/ir/dev/<id>/set` | in | air conditioner `{"mode":"cool","temp":23,"fan":"auto","swing":"off"}`, fan `{"on":true,"speed":2,"osc":true}`, lamp `{"on":true,"br":3,"ct":1}`; `"sync":true` only corrects the state and sends nothing; only the fields to change |
| `<topic>/ir/dev/<id>/set/<field>` | in | one field as plain text: `cool`, `23.5`, `true` |
| `<topic>/ir/dev/<id>/state` | out, retained | state of an air conditioner, a fan or a lamp |

Messages may be up to 8 KB; a longer one is answered with the error `tooLong`. **Retained commands are ignored**, otherwise a code would be sent again after every reconnect.

| `cmd/` | Payload | Effect |
|---|---|---|
| `run` | `3`, `{"id":3}` or `{"name":"TV power"}` | send a preset |
| `learn` | any, `false` stops | wait up to 30 s for a code |
| `get` | `{"id":3}` or `{"last":true}` | the full code on `<topic>/ir/event` |
| `press` | `{"dev":31,"k":"power"}` | send a key of a remote, a fan or a lamp |
| `set` | `{"dev":32,"mode":"cool"}` | change an air conditioner, a fan or a lamp (`"sync":true`: state only, nothing sent) |
| `settings` | JSON with the keys below | change settings |

Codes and devices are **changed only on the web page** (or over HTTP); such commands over MQTT are answered with `webOnly`.

```text
<topic>/ir/event   {"event":"sending","dev":31,"k":"power"}
<topic>/ir/event   {"event":"error","cmd":"run","reason":"notFound"}
```

The same commands exist over HTTP: `POST /api/ir/<name>` and `POST /api/ir/send` with the same payload, also `save`, `rename`, `delete`, `dev_save`, `dev_delete` and `ac_identify`. `GET /api/ir/status`, `/presets`, `/preset?id=3`, `/preset?last=1`, `/devices`, `/device?id=31`, `/ac_models`, `/settings`, `/export`. All formats: [IR_INTERFACES.md](https://github.com/xyzroe/xzg_ir_component/blob/main/docs/IR_INTERFACES.md). They need the web login if it is on.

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
Discovery is switched on with the existing switch on the MQTT page.

The device of the gateway has:

- **IR transmitter / IR receiver** (the receiver only while *Listen continuously* is on; [MQTT Infrared](https://www.home-assistant.io/integrations/infrared.mqtt/)): need HA **2026.8** or newer. HA integrations that speak an infrared protocol use them. An older HA ignores them, everything else works there too.
- **IR status**.

Each IR device is a device of its own, only with a transmitter pin: a **remote** has a button for each key, an **air conditioner** a climate entity with the controls it really has (`climate.turn_on` brings the last mode back), a **fan** a fan entity and buttons for its own keys. Renaming keeps the entity ids and the history.

The preset entities of the version before (buttons, select, name, learn, save, delete) are removed after the update. Make a remote with the codes you need: choose them in *Type*.

HA has no action to send a raw code through the infrared entity. Use a key of a remote or `mqtt.publish` to `<topic>/ir/send`. The receiver entity does not show codes that no integration knows; use an MQTT trigger on `<topic>/ir/received` (with *Listen continuously* on).

## HOMEd
With HOMEd discovery on, the gateway creates a separate device *`<name>` IR* in the Custom service (2.2.0 or newer) with a retained message on `<homed>/custom/ir_<device id>`:

- **IR code** with *Learn* and *Send*, and the status.
- Each IR device is a device of its own, named `TV (<name> d31)`: a remote with buttons, an air conditioner as thermostat, a fan with switch and speed. HOMEd keeps the first name: a later rename does not reach it.
- The status does not show *learning*: otherwise the page of HOMEd would show the code before the learned one.
- Codes learned by a Tuya remote (TS1201) have another format and do not fit.

## Limits
| Flash | Presets | Space |
|---|---|---|
| 4 MB | 24 | 48 KB |
| 8 MB | 64 (48 without PSRAM) | 256 KB |
| 16 MB | 128 (48 without PSRAM) | 512 KB |

- At most 16 devices with 64 keys each. A device is one file and shares the space above with the presets.
- Presets and devices are stored in `/persist/ir`. They survive updates and a factory reset, but not a clean install with the `-full.bin` file.
- The backup on the Tools page contains the IR settings and pins, **not** the presets and devices. Use *Export* for the presets; devices cannot be exported.
- A classic ESP32 can receive codes of up to 384 timings without a pause. Longer ones can be sent, but not learned.
- Everyone with access to the MQTT broker can send codes and read the received ones.

## Build without protocols
`CONFIG_XZG_IR_PROTOCOLS` (default on) switches encoding and decoding of all protocols. To save flash, build with `CONFIG_XZG_IR_PROTOCOLS=n` in `sdkconfig.defaults`. Then both protocol lists are empty, the web page offers only raw timings, received codes have no protocol fields, and a protocol code is refused with `noProtocols`. Presets with a protocol stay in the list but cannot be sent. Raw codes work as before.

`CONFIG_XZG_IR_CLIMATE` (default on, needs the protocols) switches only the models of air conditioners. Without it air conditioners work with learned states; a device with a model stays in the list and answers `noModel`.

Measured with the variant `esp32-4mb` (app partition 2228224 B), component v0.3.0:

| | everything (default) | `XZG_IR_CLIMATE=n` | `XZG_IR_PROTOCOLS=n` |
|---|---|---|---|
| Firmware file | 1815712 B | 1807552 B | 1795872 B |
| Free in the app partition | 412512 B | 420672 B | 432352 B |
| IR component, flash | 51698 B | 44113 B | 34047 B |
| IR component, static RAM | 814 B | 814 B | 810 B |


## Errors
`badJson`, `badTimings`, `badCode` (unknown protocol, or fields that do not fit it), `noProtocols` (firmware built without protocols), `badName`, `badValue`, `nameUsed`, `notFound`, `noLast` (nothing learned or received), `busy`, `blocked` (web files or loader are being written, or a radio is being flashed; a check for updates does not block), `noTx`, `noRx` (no pin), `noSpace`, `noStorage`, `tooLong`, `timeout` (nothing received in 30 s), `noMem`, `unknownCmd`, `sendFailed`, `webOnly` (changes only over the web page), `notLearned` (no code for this state or speed), `noModel` (the model is not in this firmware).
