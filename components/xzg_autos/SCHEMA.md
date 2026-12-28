# xzg_autos rule schema v1 (FROZEN CONTRACT)

Source of truth for A1 (engine), A2 (tests), A4 (REST), A5 (UI). Sections 1-3 are copied verbatim from
`screens/plan-autos-v1-2026-12-28/PLAN.md` §4, §5, §9. Section 4 ("Contract clarifications") is binding and
wins over sections 1-3 where they differ. Example: `schema/example.json` (every block at least once).

---

## 4. Rule JSON format (interface contract, fixed)

The file `/persist/auto/rules.json` is an object with `{"v":1,"rules":[...]}`.

```json
{"v":1,"rules":[
 {"id":1,"name":"Hall light","on":true,"mode":"restart",
  "when":[{"t":"zb","dev":"0x00124b0000000001","key":"occupancy","eq":true}],
  "if":[{"c":"time","from":"sunset","to":"23:30"},{"c":"zb","dev":"0x00124b0000000003","key":"illuminance","lt":30}],
  "do":[{"a":"zb","dev":"0x00124b0000000002","set":{"state":"ON"}},
        {"a":"wait","s":120},
        {"a":"zb","dev":"0x00124b0000000002","set":{"state":"OFF"}}]}
]}
```

- `id`: 1-255, unique. `name`: ≤ 24 characters. `on`: bool.
- `mode`: `single` (ignore the trigger while running), `restart` (default), or `queued` (depth 2).
- `when`: 1-4 triggers, combined with OR.
- `if`: 0-4 conditions, combined with AND. Use the `any` block for OR.
- `do`: 1-8 actions. Optional `else`: 0-4 actions, run when the `if` conditions fail.
- **Comparators**, on any value trigger or condition (one per block): `eq`, `ne`, `lt`, `gt`, `le`, `ge`, `chg` (any change, the default), `cross` (`{"cross":25}` fires when the value passes the threshold in either direction; `"up"`/`"down"` with `dir`). Numbers are compared as float; strings and bools by exact JSON literal.
- **Template in strings** (MQTT payload, `set` values): `{{val}}`, `{{old}}`, `{{dev}}`, `{{key}}`, `{{var.NAME}}`. That is all; there are no expressions.
- **Devices** are referenced by IEEE / MAC / group id, not by friendly name. Renames do not break rules; the UI shows names.

### Limits (enforced by the parser; error `{"err":"limit","path":"rules[3].do"}`)

| | 4 MB or no PSRAM | PSRAM |
|---|---|---|
| Rules | 16 | 48 |
| Triggers / conditions / actions per rule | 4 / 4 / 8 (+4 else) | same |
| File size | 8 KB | 24 KB |
| String pool | 2 KB | 6 KB |
| MQTT topic / payload in a rule | 96 / 128 B | 128 / 256 B |
| Queue | 16 | 32 |
| `wait` | 1 s - 24 h | same |

The limits come from `autos_limits_t`, which the glue fills from `esp_psram_get_size()`.

## 5. Block list (v1) with API mapping

Each line gives the JSON tag, its meaning, and the source API verified at the pinned tag / origin/main.

### 5.1 Triggers (`when[].t`)

| Tag | Fields | Source |
|---|---|---|
| `zb` | `dev`, `key`, comparator | `xzg_zigbee_config_t.change`, kind `ZB_CH_VALUE` (coordinator v0.9.0 `include/xzg_zigbee.h:11,24-32,47`); `val`/`old` are JSON literals |
| `zb_action` | `dev`, `key` (default `action`), `eq` | `ZB_CH_ACTION` (`xzg_zigbee.h:12`): fires every time, also for a repeated value (button presses) |
| `zb_avail` | `dev`, `state`: `online`/`offline`/`joined`/`left` | `ZB_CH_ONLINE/OFFLINE/JOINED/LEFT` (`xzg_zigbee.h:13-17`) |
| `zb_net` | none | `ZB_CH_NETWORK` (`xzg_zigbee.h:20`): coordinator state changed |
| `ble` | `mac`, `prop`, `inst` (default 1), comparator | `xzg_ble_config_t.change` / `ble_change_t` (BLE v0.3.0 `include/xzg_ble.h:24-30,42`); the number is `raw / 10^dec` |
| `ir` | `preset` (name) **or** `proto`+`code` | `xzg_ir_config_t.received(json,n)` (IR v0.3.1 `include/xzg_ir.h:67`). The glue extracts the preset match / protocol / code from the JSON of `T/ir/received` |
| `radio` | `uart` (1-2, 0 = any), `ev`: `info`/`fw` | `radio_events_set_cb()` (`main/radio_events.h:9-10`) |
| `mqtt` | `topic` (exact, or with `+`/`#`), optional comparator on the payload (`eq` string/number, or `key` = JSON field of the payload) | new tap in `main/mqtt.c` event handler, before `handle_cmd` (`main/mqtt.c:302`); subscribe through the client, as `mqtt_zb_subscribe` does (`main/mqtt.c:132`) |
| `time` | `at` `"HH:MM"` or `"sunrise"`/`"sunset"` with `off` (minutes ±), `days` bitmask | esp_timer once per minute in the glue; needs `timesync_valid()` (`main/timesync.h:9`) |
| `every` | `s` (10 s - 24 h) | per-rule interval in the minute/second tick |
| `boot` | none | after the start delay (§7) |
| `net` | `state`: `up`/`down` (eth/wifi) | the network glue's existing IP event; glue posts the event |
| `mqtt_conn` | `state`: `up`/`down` | MQTT_EVENT_CONNECTED/DISCONNECTED in `main/mqtt.c` |
| `heap` | `lt` (bytes) | 10 s sample with hysteresis 4 KB |
| `rule` | `id` | another rule finished (simple chaining, depth-limited, see §7) |

### 5.2 Conditions (`if[].c`)

| Tag | Fields | Source |
|---|---|---|
| `zb` | `dev`, `key`, comparator | `xzg_zigbee_get()` (`xzg_zigbee.h:52`); called from the auto task, **never inside `change`** |
| `zb_online` | `dev` | `xzg_zigbee_get` age, or the last ONLINE/OFFLINE event cached by the glue (simplest: an 8-entry availability cache filled from the events) |
| `ble` | `mac`, `prop`, `inst`, comparator, `max_age` | `xzg_ble_get()` (`xzg_ble.h:52`) |
| `time` | `from`, `to` (`HH:MM` or sunrise/sunset ± off; wraps over midnight) | local time; false while the clock is not synced |
| `days` | bitmask Mon..Sun | same |
| `var` | `name`, comparator | engine variables |
| `rule_on` | `id`, `on` | engine |
| `mqtt_up` | bool | mqtt connected flag |
| `any` | array of ≤ 4 simple conditions (OR) | engine |
| `not` | one condition | engine |
| `for` | on a trigger: `"for":60` = the value stays true for N seconds | a timer re-checks with the getter; cancelled by an opposite event |

### 5.3 Actions (`do[].a`)

| Tag | Fields | Target API |
|---|---|---|
| `zb` | `dev` (device IEEE or group `group_N`), `ep` (0), `set` (object, templates allowed) | `xzg_zigbee_set(ieee, ep, json)` (`xzg_zigbee.h:56`): queue only, any task. A group is the pseudo-IEEE (`zb_group_ieee()`) |
| `ir` | `preset` (name) or `code` object | `xzg_ir_command("send"/preset name, json, len, NULL)` (`xzg_ir.h:95`); NULL reply = queue |
| `ble` | `cmd`, `json` | `xzg_ble_command(name, json, len, NULL)` (`xzg_ble.h:61`) |
| `mqtt` | `topic` (absolute, or relative `~/x` = `<mqttCfg.topic>/x`), `payload` (template), `retain`, `qos` 0/1 | new `mqtt_auto_publish()` in `main/mqtt.c`, which uses `esp_mqtt_client_enqueue` (non-blocking) and refuses when disconnected. Topics `<topic>/cmd/#` are **refused**, so a rule cannot drive the gateway's own commands |
| `radio_reset` | `uart` 1-2 | `zb_ctl_can_reset(idx)` + `zb_ctl_run_async(idx, ZB_SEQ_RESET)` (`main/zb_ctl.h:31,33`); not while `zb_ctl_is_busy`; **at most 1 per 10 min per UART** |
| `wait` | `s` | engine timer; the task does not block |
| `var` | `name`, `set` (literal / `{{val}}`) or `add` (number) | engine |
| `rule` | `id`, `on` (true/false/`toggle`) | engine |
| `log` | `text` (template) | log ring + SSE `auto_log` + `ESP_LOGI` |
| `restart` | none | `esp_restart()` after 3 s; **at most 1 per hour**, never within 10 min of boot; counts as a planned restart (not a crash) |

Excluded from v1:
- HTTP/webhook, GPIO, BSL, firmware install, network settings, permit join;
- writes to settings or the file system;
- Zigbee set result as a trigger (`ZB_CH_SET_RESULT` is only logged).

## 9. REST, SSE and MQTT API (contract, fixed)

| Method / path | Body / answer |
|---|---|
| `GET /api/auto` | `{"on":true,"safe":false,"suspect":0,"limits":{"rules":16,"trig":4,"cond":4,"act":8,"file":8192},"drops":0,"rules":[{"id":1,"on":true,"runs":12,"last":1735412345,"res":"ok"|"cond"|"rate"|"err:<code>"}]}` |
| `GET /api/auto/rules` | the raw rules file (`{"v":1,"rules":[]}` when none) |
| `POST /api/auto/rules` | full file. `200 {"ok":true}`, or `400 {"err":"<code>","path":"rules[2].when[0].dev","msg":"..."}`. Header `X-XZG: 1` |
| `POST /api/auto/check` | same body, validates only (no save) |
| `POST /api/auto/run` | `{"id":1}`: runs the actions now (conditions skipped) |
| `POST /api/auto/rule` | `{"id":1,"on":false}`: enables or disables one rule (persisted) |
| `POST /api/auto/cfg` | `{"on":true,"lat":50.4,"lon":30.5}` |
| `POST /api/auto/safe` | `{"off":true}`: leaves safe mode, clears the counters |
| `GET /api/auto/log` | the log ring as text |
| SSE `auto_log` | one line: `"<t> r<id> <text>"` |
| SSE `auto_state` | `{"id":1,"res":"ok"}` after each run |

Error codes: `json`, `version`, `limit`, `field`, `type`, `dup_id`, `unknown_block`, `unsupported` (block compiled out in this variant), `persist`.

**MQTT:**
- `<topic>/cmd/autos` with `ON`/`OFF` switches the engine (added to `s_cmds` in `main/mqtt.c`).
- State goes to `<topic>/autos` as `{"on":..,"safe":..,"drops":..}`, retained.
- The HA discovery switch is optional and **not** in v1.

## Contract clarifications (step 0, binding)

### C1. Field details
- `id` 1-255; `name` 0-24 chars (UTF-8 bytes counted); `on` default true; `mode` default `restart`; `queued` keeps at most 2 pending runs.
- **Devices.** Zigbee `dev`: `"0x"` + 16 hex digits (IEEE), or `"group_N"` (N = 1-65535 decimal; actions only, resolved with `port->zb_group`). BLE `mac`: `"aa:bb:cc:dd:ee:ff"` (case-insensitive). Anything else: `field`.
- `ep` (zb action) 0-255, default 0 (= the device default).
- **Comparators.** At most one of `eq ne lt gt le ge chg cross` per block; none = `chg` on triggers, and for conditions "value exists". `lt/gt/le/ge/cross` need a number, otherwise `type`. `cross` takes a number; optional `"dir":"up"|"down"` (default both). `chg:true` only.
  `eq`/`ne` with a string compare against the JSON literal of the value, so `"eq":"ON"` matches the value `"ON"` (stored as `"\"ON\""`). Numbers compare as float (so `"21.0"` == 21), bools as `true`/`false`.
- **`for`** (trigger option, seconds 1-86400): allowed on `zb`, `ble` triggers only; the trigger fires when the comparator has held for N s (re-checked with the getter at expiry; an event that makes it false cancels).
- **`time` trigger:** `at` = `"HH:MM"` | `"sunrise"` | `"sunset"`; `off` minutes -720..720 (sun only); `days` bitmask bit0 = Monday .. bit6 = Sunday, default 127. Fires once per matching minute.
- **`time` condition:** `from`/`to` each `"HH:MM"` | `"sunrise"` | `"sunset"`, with `from_off`/`to_off` minutes; `from` > `to` wraps over midnight; `from` == `to` = never.
- **`days` condition:** `days` bitmask as above.
- **`every`**: `s` 10-86400; first fire `s` seconds after the swap.
- **`heap`** trigger: `lt` bytes; fires on crossing below, re-arms when the value is >= `lt + 4096`.
- **`net`** trigger `state` `up`/`down`; **`mqtt_conn`** `state` `up`/`down`; **`zb_avail`** `state` `online|offline|joined|left`.
- **`radio`** trigger: `uart` 0-2 (0 = any), `ev` `info`/`fw` (default `info`).
- **`ir`** trigger: `preset` (name, <= 23 chars) **or** `proto` (name, <= 15) + optional `code` (hex text, compared case-insensitively; byte protocols: `"0x"` + the `data` hex of `T/ir/received`, e.g. `"0x11DA2700C5"`; address/command protocols: `"0x%lX"` of `address<<16 | command`, e.g. NEC address 4 command 8 = `"0x40008"`). Action: `preset` (sent as `ir_cmd(preset, NULL, 0)`; the glue turns that into IR command `run` `{"name":preset}`) **or** `code` object (sent as `ir_cmd("send", <code object JSON>, len)`).
- **`ble`** action: `cmd` (command name) + `json` (object, passed as text).
- **`mqtt`** trigger: `topic` (filter, `+`/`#`), optional `key` (top-level JSON field of the payload), optional comparator on that value (or on the payload head when no key). Action: `topic` (absolute, or `"~/x"` = `<mqttCfg.topic>/x`), `payload` (string template, default `""`), `retain` default false, `qos` 0/1 default 0.
- **`var`** action: `name` (<= 11 chars, `[A-Za-z0-9_]`), exactly one of `set` (literal or template string) / `add` (number). Unknown variable reads as absent; at most `AU_VARS` (8) distinct names per set, else `limit`.
- **`rule`** action: `id`, `on` = `true`/`false`/`"toggle"`. **`rule`** trigger: `id` (another rule finished its actions, ok result); chaining depth <= 2.
- **`rule_on`** condition: `id`, `on` (bool, default true). **`mqtt_up`** condition: `up` bool (default true). **`zb_online`** condition: `dev`, `online` bool (default true); the engine keeps an 8-entry availability cache filled from `AU_K_ONLINE/OFFLINE/JOINED/LEFT` events (device not in the cache: `zb_get(dev, "")`, the glue's availability answer, see `autos_port.h`: online iff found and age < 3600 s; the glue reports age 0 online / UINT32_MAX offline).
- **`any`**: `of` = array of 1-4 conditions (no nested `any`); **`not`**: `of` = one condition object.
- **`log`** action: `text` template <= 96 bytes. **`wait`**: `s` 1-86400. **`radio_reset`**: `uart` 1-2. **`restart`**: no fields.
- Unknown keys inside a block: ignored (forward compatibility). Unknown `t`/`c`/`a` tag: `unknown_block`. Blocks whose AU_BLK_* bit is clear: `unsupported`.
- **Templates** (`payload`, `set` string values, `log.text`, `var.set`): `{{val}}` `{{old}}` `{{dev}}` `{{key}}` `{{var.NAME}}`; JSON-literal values are inserted *without* their string quotes. Unknown placeholder = inserted verbatim. Expanded size cap = limits.payload.
- **Error path** syntax: `rules[i].when[j].field`, `rules[i].if[j].of[k]`, `rules[i].do[j]`, `rules[i].else[j]`; whole-file errors have path `""`. First error wins.

### C2. Block availability bits (`blocks_mask`, `GET /api/auto` `"blocks"`)
| Bit | `blocks` name | Tags |
|---|---|---|
| AU_BLK_ZB | `zb` | `zb`, `zb_action`, `zb_avail`, `zb_net` triggers; `zb`, `zb_online` conditions; `zb` action |
| AU_BLK_BLE | `ble` | `ble` trigger/condition/action |
| AU_BLK_IR | `ir` | `ir` trigger/action |
| AU_BLK_RADIO | `radio` | `radio` trigger, `radio_reset` action |
| AU_BLK_MQTT | `mqtt` | `mqtt` trigger/action, `mqtt_conn` trigger, `mqtt_up` condition |
| AU_BLK_SYS | `sys` | `restart` action |

Always available (no bit): `time`, `every`, `boot`, `net`, `heap`, `rule` triggers; `time`, `days`, `var`, `rule_on`, `any`, `not` conditions; `wait`, `var`, `rule`, `log` actions. In v1 every build sets all bits except `AU_BLK_ZB` in `-minimal`.

### C3. Event record mapping (producer -> `au_event_t`)
| Source | src / kind | fields |
|---|---|---|
| zb `ZB_CH_VALUE` | ZB / VALUE | dev=ieee, ep, key, val, old (JSON literals, truncated) |
| zb `ZB_CH_ACTION` | ZB / ACTION | dev, ep, key (`action` or the reported key), val |
| zb `ONLINE/OFFLINE/JOINED/LEFT` | ZB / same | dev |
| zb `ZB_CH_NETWORK` | ZB / NET | val = state text |
| ble change | BLE / VALUE | dev = MAC (big-endian u48), prop, inst, val = `%g` of raw/10^dec, old likewise |
| ir received | IR / IR | key = preset name or "", val = code text, old = protocol name |
| radio tap | RADIO / RADIO_INFO or RADIO_FW | ep = uart 1-2 |
| mqtt rx | MQTT / MQTT_MSG | ep = filter index of `autos_mqtt_filters()`, key = topic tail, val = payload head or extracted field |
| system | SYS / BOOT, NET_UP, NET_DOWN, MQTT_UP, MQTT_DOWN, HEAP | HEAP: val = free bytes decimal |
`key_h = autos_hash(key)`. `flags |= AU_F_ORIGIN_AUTO` when the glue's loop-guard cache matches; such events never trigger the rule that caused them (the engine records the last rule that did a `zb` set per (dev,key) itself; the flag just says "ours").
Subscription mask: bit `1u << kind`. The glue copies mask, device list and mqtt filters at swap time; producers never touch an `au_set_t`.

### C4. Who does what (engine vs glue)
- Engine: parse, matching, conditions, templates, run state, `wait`/`every`/`time`/`for` deadlines (from `autos_engine_tick`), per-rule rate limit (10 runs / 10 s -> off 60 s, logged, not persisted), global cap 20 actions/s, rule chaining depth, variables, availability cache, `heap` hysteresis, status JSON.
- Glue: queue/task, pause (flash mode, OTA), 60 s start delay, loop-guard echo cache (last 8 (dev,key) set by rules, 2 s) and own-publish topic hash (1 s), radio reset limit (1/10 min/uart), restart limit (1/h, not < 10 min uptime), safe mode, rules file, `autoCfg`.
- `last` in status is unix time from `port->wall` (0 when never ran or the clock was unset).

### C5. REST additions (binding for A3/A4/A5)
- `GET /api/auto` full body: `{"on":bool,"safe":bool,"suspect":N,"running":bool,"zbActive":bool,"lat":F,"lon":F,"limits":{"rules":16,"trig":4,"cond":4,"act":8,"els":4,"file":8192,"topic":96,"payload":128},"blocks":["zb","ble","ir","radio","mqtt","sys"],"drops":N,"clock":bool,"rules":[{"id":1,"name":"..","on":true,"runs":12,"last":1735412345,"res":"ok"}]}`. Produced by `auto_glue_status_json()`; `rules` from `autos_engine_status_json()`.
- Answers: success `200 {"ok":true}`; validation `400 {"err":"<code>","path":"..","msg":".."}`; missing/invalid `X-XZG` or Origin mismatch `403 {"err":"forbidden"}`; unknown rule id in `/run`, `/rule` `404 {"err":"field","path":"id"}`; engine off/safe/paused `409 {"err":"off"}`; file write failure `500 {"err":"persist"}`. Body > limits.file: `400 {"err":"limit","path":""}`.
- `GET /api/auto/rules` and `/log`: `Content-Type: application/json` / `text/plain`.
- `POST /api/auto/rules` with an invalid file leaves the saved file and running set untouched.
