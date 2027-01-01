# Automations

The gateway runs simple rules by itself, without Home Assistant or a broker: *when* something happens, *if* some conditions hold, *do* some actions. Example: a Zigbee motion sensor turns a lamp on after sunset and off two minutes later.

`<topic>` = MQTT base topic from the MQTT page (default `XZG`).

## Turning it on
**Automations** in the menu, tabs *Rules* and *Settings*. The switch at the top (or in **Settings → General → Modules**, [MODULES.md](MODULES.md)) starts the engine; the menu entry is shown only while it is on. The engine starts 60 s after boot (*Settings* → start delay, 10-600 s). Without a set clock (no NTP yet) time triggers wait and the `time`/`days` conditions are false. The page shows this.

Enter latitude and longitude on the *Settings* tab if you use `sunrise`/`sunset`. Polar day or night: no sun event that day. 
Over MQTT: `<topic>/cmd/automation` with `ON` or `OFF`. The state is published retained to `<topic>/automation` as `{"on":true,"safe":false,"drops":0}`.

The switch is saved as `on` in the `automationCfg` settings group (in the backup too); it is off by default and in old configs and backups without the key. Turning it off stops the engine at once, no reboot. The root status `GET /api/status` has it as `auEnbl` (the key is missing when the build has no automations).

## Rules
A rule has an `id` (1-255), an optional `name`, `on` (default `true`), a `mode`, and four lists:

- `when`: triggers, any one starts the rule (OR), 1-4;
- `if`: conditions, all must hold (AND), 0-4;
- `do`: actions, run in order, 1-8;
- `else`: actions when a condition fails, 0-4.

`mode`: `restart` (default, a new trigger stops a running `wait` and starts again), `single` (ignored while running), `queued` (at most 2 waiting runs, each with its own trigger value; more are dropped).

Edit the rules in the form editor or as JSON (*JSON* tab). *Check* validates without saving. An invalid file is never saved: the error names the field, for example `rules[2].when[0].dev`.

```json
{"v":1,"rules":[
 {"id":1,"name":"Hall light","when":[{"t":"zb","dev":"0x00124b0000000001","key":"occupancy","eq":true}],
  "if":[{"c":"time","from":"sunset","to":"23:30"}],
  "do":[{"a":"zb","dev":"0x00124b0000000002","set":{"state":"ON"}},{"a":"wait","s":120},
        {"a":"zb","dev":"0x00124b0000000002","set":{"state":"OFF"}}]}]}
```

Limits: without PSRAM 16 rules, file ≤ 8192 bytes, MQTT topic ≤ 96, payload ≤ 128 bytes; with PSRAM 48 rules, 24576 bytes, 128 and 256 (`GET /api/automation` → `limits`). 8 variables.

## Zigbee only in local coordinator mode
The `zb`, `zb_action`, `zb_avail`, `zb_net` triggers, the `zb`/`zb_online` conditions and the `zb` action work only while the gateway itself is the Zigbee coordinator (**Zigbee** page, local mode). In LAN bridge mode (Zigbee2MQTT, ZHA ... over TCP) the gateway does not see device values: the page marks these blocks, and the rules stay saved. The `-minimal` firmware has no coordinator: these blocks are refused with `unsupported`.

BLE blocks need BLE in parser mode, IR blocks the IR pins.

## Values and comparisons
One comparator per block: `eq`, `ne`, `lt`, `gt`, `le`, `ge`, `chg` (any change; default for triggers), `cross` (passes a threshold; `"dir":"up"` or `"down"`, default both). Numbers compare as numbers (`21.0` = 21), strings exactly (`"eq":"ON"`), bools as `true`/`false`. Strings longer than 31 characters cannot be compared.

`for` (seconds, `zb` and `ble` triggers): fire only when the comparison has held that long.

Devices: Zigbee `"0x"` + 16 hex digits (the pickers fill it in), for actions also `"group_N"`; BLE `"aa:bb:cc:dd:ee:ff"`.

Templates in `payload`, `set` texts, `log` and `var` are replaced when the rule runs, with the data of the event that started it (the editor shows them as chips with a label):

| Template | Editor label | Becomes |
|---|---|---|
| `{{val}}` | New value | the new value: Zigbee/BLE value, the MQTT payload (or its `key` field), the remote action |
| `{{old}}` | Previous value | the value before the change (Zigbee and BLE; empty for MQTT) |
| `{{dev}}` | Device | the device that started the rule |
| `{{key}}` | Property | the property / field name |
| `{{var.NAME}}` | Variable | the value of the variable `NAME` |

Example: a remote `toggle` → `{"a":"mqtt","topic":"~/remote","payload":"{{val}}"}` publishes `toggle`. In triggers without a value (`time`, `every`, `boot` ...) `{{val}}` is empty. User guide with examples: [automation.md](automation.md).

BLE values compare like Zigbee values: a button or dimmer event is its word (`"eq":"press"`, `"double_press"` ...), an on/off value is `true`/`false`, numbers as numbers; `{{old}}` and `cross` use the previous value seen since the engine started. BLE `prop` is a number: the position of the value name in `bleProps` of `GET /api/automation` (1 = `temperature`, 2 = `humidity` ...); the editor fills it in. A whole MQTT payload without `key` that is plain text (`ON`) compares as a string: `"eq":"ON"`.

## Block reference
### Triggers (`"t"`)
| Block | Fields | Fires when |
|---|---|---|
| `zb` | `dev`, `key`, comparator, `for` | a device value changes |
| `zb_action` | `dev`, `key` (default `action`), comparator | a button/remote action |
| `zb_avail` | `dev`, `state` `online`/`offline`/`joined`/`left` | availability changes |
| `zb_net` | | the Zigbee network state changes |
| `ble` | `mac`, `prop`, `inst`, comparator, `for` | a BLE sensor value changes |
| `ir` | `preset` **or** `proto` + `code` | an IR code is received (`code`: `"0x"` + data hex, or `"0x"` + hex of address·65536 + command, e.g. NEC 4/8 = `"0x40008"`) |
| `radio` | `uart` 0-2 (0 = any), `ev` `info`/`fw` | the radio was read again (after a reset, also the `radio_reset` action) / firmware update state |
| `mqtt` | `topic` (`+`/`#`), `key`, comparator | a message arrives (not for the IR topics `<topic>/ir/...`) |
| `mqtt_conn` | `state` `up`/`down` | broker connection changes |
| `time` | `at` `HH:MM`/`sunrise`/`sunset`, `off` minutes, `days` | at that minute |
| `every` | `s` 10-86400 | periodically |
| `boot` | | the engine started |
| `net` | `state` `up`/`down` | network changes |
| `heap` | `lt` bytes | free heap falls below |
| `rule` | `id` | another rule finished OK (chaining depth ≤ 2) |
| `gw` | `key` (see below), comparator like `zb` (none = any change), `for` | a property of the gateway itself changes. Example: `{"t":"gw","key":"eth","eq":"0"}` |

### Conditions (`"c"`)
| Block | Fields |
|---|---|
| `zb` | `dev`, `key`, comparator (value now) |
| `zb_online` | `dev`, `online` |
| `ble` | `mac`, `prop`, `inst`, comparator |
| `time` | `from`, `to` (`HH:MM`/`sunrise`/`sunset`), `from_off`, `to_off`; over midnight allowed |
| `days` | `days` bitmask, bit 0 = Monday … bit 6 = Sunday |
| `var` | `name`, comparator |
| `rule_on` | `id`, `on` |
| `mqtt_up` | `up` |
| `ir` | `dev` (an air conditioner or fan), `key` (`on` `mode` `temp` `fan` `swing` of an air conditioner, `on` `speed` `osc` of a fan), comparator. Example: `{"c":"ir","dev":32,"key":"mode","eq":"cool"}`. **The state is assumed** from the last command sent: presses on the original remote are seen only with *Listen continuously* on (IR page), and the appliance gives no real feedback. A condition only: there is no trigger on an IR state change |
| `any` | `of`: 1-4 conditions, one must hold |
| `not` | `of`: one condition |
| `gw` | `key`, comparator; false when the property has no value (no such sensor) |

**Gateway (`gw`) keys:** `temp` board sensor °C (+ `tempOffset`), `temp2` 1-Wire DS18B20 °C (text like `"21.5"`, sampled every 10 s, an event on a change ≥ 0.1 °C; absent sensor = no value), `eth` (Ethernet has an IP), `wlan` (Wi-Fi STA has an IP), `ap` (access point started), `mqtt` (broker connected), `vpn` (WireGuard connected or Husarnet up): `"1"` / `"0"`, checked every second.

### Actions (`"a"`)
| Block | Fields |
|---|---|
| `zb` | `dev` (or `group_N`), `ep`, `set` object (as MQTT `.../set`) |
| `ble` | `cmd`, `json` |
| `ir` | `preset` (name) **or** `code` object (as IR `send`) **or** an IR virtual device: `dev` (id) + `k` (key of a remote or fan, IR `press`) or `set` (`on` `mode` `temp` `fan` `swing` of an air conditioner, `on` `speed` `osc` of a fan, IR `set`). Example: `{"a":"ir","dev":32,"set":{"mode":"cool","temp":23}}`. The editor offers only what the device can do: the modes, temperatures, fan and swing steps of its model, or of its learned keys; for a fan *Press a key* or *Control* (power, the learned speeds `s1`…, oscillation when `osc` is learned). A refused IR command (deleted device, unlearned state, a value the model lacks, busy, sending blocked) fails the action: result `err:refused` and a log line `ir <cmd>: <reason>`; a send that fails later in the IR task is logged as `ir send failed: <reason>` for the rule |
| `mqtt` | `topic` (absolute or `~/x` = `<topic>/x`), `payload`, `retain`, `qos` 0/1 |
| `wait` | `s` 1-86400 |
| `var` | `name`, `set` or `add` |
| `rule` | `id`, `on` `true`/`false`/`"toggle"` |
| `log` | `text` (≤ 96) |
| `radio_reset` | `uart` 1-2 (at most once per 10 min per radio) |
| `restart` | (at most once per hour, not in the first 10 min) |

The full contract: [xzg_automation_component SCHEMA.md](https://github.com/xyzroe/xzg_automation_component/blob/v0.5.0/SCHEMA.md).

## Protection
- A rule that runs more than 10 times in 10 s is paused for 60 s (logged). All rules together: at most 20 actions per second; actions over that are skipped (logged, result `err:limit`). All four numbers are on the *Settings* tab (runs 1-100, window 1-255 s, pause 1-3600 s, cap 1-100/s; *Defaults* restores them); they apply at once, without a restart.
- A value set by a rule does not trigger the rule that set it again (loop guard); other rules see it. A message a rule publishes does not trigger any rule on that topic for 3 s. Rules cannot publish to `<topic>/cmd/...`.
- Events are queued; when the queue is full they are dropped and counted (`drops`). While the radio is in flash mode or an OTA update is written, nothing runs.
- **Safe mode:** two crashes while the same rule runs disable that rule; three crash resets within 10 min turn the engine off. The page shows it; *Leave safe mode* turns it back on.

## HTTP API
`GET /api/automation` (state), `GET|POST /api/automation/rules`, `POST /api/automation/check`, `/run` `{"id":1}`, `/rule` `{"id":1,"on":false}`, `/cfg` `{"on":true,"lat":50.45,"lon":30.52,"rateN":10,"rateWin":10,"rateOff":60,"cap":20,"delay":60}` (every key optional, absent = unchanged; the state has them under `tune`), `/safe` `{"off":true}`, `GET /api/automation/log`, `GET /api/automation/check?id=N` (conditions of rule N evaluated now, nothing runs: `{"id":N,"c":[{"i":0,"ok":true,"v":"21.5"},{"i":1,"ok":false,"of":[...]}]}`, `of` = children of `any`/`not`, `v` = the value read). Every POST needs the header `X-XZG: 1`. Answers: 400 with `{"err":..,"path":..}`, 403 forbidden, 404 unknown rule, 409 engine off, 500 file write failed.

### Trace and gateway properties in the state
- Each rule in `GET /api/automation` `rules` has `tt` (index of the trigger in `when` that started the last run) and `tc` (index of the first false condition in `if`) when they are known; a manual run has no `tt`, a run where all conditions held has no `tc`. The SSE event `automation_state` `{"id":1,"res":"cond","tt":0,"tc":1}` carries the same fields.
- While a rule is still running (for example in a `wait`), its status and `automation_state` carry `"run":1` (with `tt`/`tc` known so far); the rule list shows a *running* badge until the next state without `run`. Older engines send no `run`: nothing changes.
- `gw` `[{"key":"eth","bin":true},..,{"key":"temp","unit":"°C","num":true}]` lists the gateway properties; `temp`/`temp2` only when the sensor gives a value.
