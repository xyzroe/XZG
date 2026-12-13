# xzg_zigbee: contracts (phase 1, 2026-12-12)

Binding contracts for the parallel work lines of the local Zigbee coordinator (plan: `docs/zigbee-local-coordinator-plan.md`).
Changing anything here = PR touching this file first, then code. Headers in `components/xzg_zigbee/include/` are the C source of truth; this file explains them.

## 0. Decisions (taken by the contracts author, revisit via PR)

- D1 Kconfig `CONFIG_XZG_ZIGBEE` (default n, `depends on IDF_TARGET_ESP32S3`). OFF: component registers no sources, `main/zigbee_glue.c` compiles to nothing, binaries of all targets unchanged.
- D2 Runtime switch `zbCfg.mode`: 0 = off (bridge 6638 as today), 1 = local coordinator. Mutually exclusive per UART (§6).
- D3 Device id in MQTT topics = IEEE, lowercase hex without `0x`/colons (`00124b0012345678`). Friendly name only in payloads/UI/discovery names (answers plan open question 4).
- D4 Library hash = FNV-1a 32 over `lower(manufacturerName) + "\x1f" + modelId`, 8 lowercase hex chars. File path `/v1/<hash>.json`. `index.json` replaces `index.bin` from the plan (simpler, 640 × 11 B ≈ 7 KB).
- D5 Library base URL is configurable (`zbCfg.libUrl`), default empty = generic mode only until the public repo question (plan §8 Q1) is settled. http:// allowed (local test server).
- D6 One "zb" core task owns all device/network state; everything else talks to it via a queue (no locks on the device DB outside the core).
- D7 All dynamic device memory in PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)`), DB persisted as one file per device on LittleFS `/zb/dev/<ieee>.json` (crash-safe write: `.tmp` + rename).
- D8 Property/action/expose names = homed names verbatim (`status`, `level`, `colorTemperature`, `temperature`, `battery`, `linkQuality`...).
- D9 REST under `/api/zigbee/...` is a separate URI handler (wildcard), not a branch of the big `/api?action=` switch; SSE reuses `/events` (`events_send()`), event names `zb_*`.
- D10 `maxDevices` default 150, range 1..400.

## 1. Adapter interface (`include/zb_adapter.h`)

```c
typedef enum { ZB_ADP_ZSTACK = 0, ZB_ADP_EZSP, ZB_ADP_ZBOSS, ZB_ADP_ZIGATE, ZB_ADP_ESPZB } zb_adapter_type_t;
typedef struct { const char *url; uint32_t baud; bool rtscts; int uart_num; } zb_transport_cfg_t; // url "tcp://h:p" or "uart"
typedef struct { uint8_t channel; uint16_t pan_id; uint64_t ext_pan_id; uint8_t net_key[16]; bool reset_nwk; } zb_network_cfg_t;
typedef struct { char name[16]; char fw[32]; uint64_t ieee; uint16_t pan_id; uint8_t channel; uint8_t tx_power; bool up; } zb_adapter_info_t;
typedef struct {
  uint16_t dst_nwk; uint8_t dst_ep, src_ep; uint16_t profile, cluster; uint8_t radius;
  bool group; const uint8_t *data; uint16_t len; uint8_t tsn; } zb_aps_tx_t;
typedef struct ops {
  const char *name;
  esp_err_t (*init)(const zb_transport_cfg_t *t);               // open transport, sync, read version
  esp_err_t (*reset)(bool hard);                                  // hard = GPIO via chip.c (uart only)
  esp_err_t (*start)(const zb_network_cfg_t *n);                  // form or resume; ZB_EVT_NET_UP when done
  esp_err_t (*permit_join)(uint8_t seconds, uint16_t nwk);        // nwk 0xFFFC = all routers
  esp_err_t (*send_aps)(const zb_aps_tx_t *tx);                   // ZCL/raw; async, result = ZB_EVT_TX_STATUS
  esp_err_t (*send_zdo)(uint16_t dst_nwk, uint16_t cluster, const uint8_t *data, uint16_t len); // payload after TSN
  esp_err_t (*get_info)(zb_adapter_info_t *out);
  esp_err_t (*leave)(uint64_t ieee, uint16_t nwk, bool rejoin);
  void (*deinit)(void);
} zb_adapter_ops_t;
extern const zb_adapter_ops_t zb_adapter_zstack; // stage 1; others follow the same struct
```

Driver -> core: `zb_core_post(const zb_evt_t *e)` (copy semantics, never blocks > 50 ms, safe from the driver RX task).
```c
typedef enum { ZB_EVT_NET_UP, ZB_EVT_NET_DOWN, ZB_EVT_DEV_ANNCE, ZB_EVT_DEV_LEAVE, ZB_EVT_APS_RX, ZB_EVT_ZDO_RX,
               ZB_EVT_TX_STATUS, ZB_EVT_PERMIT, ZB_EVT_ADAPTER_ERR,
               ZB_EVT_CMD /* from API/MQTT, see zb_cmd_t */ } zb_evt_type_t;
typedef struct { zb_evt_type_t type; uint64_t ieee; uint16_t nwk; uint8_t src_ep, dst_ep, lqi, tsn, status;
                 uint16_t cluster, profile; uint16_t len; uint8_t *data; /* PSRAM, owned by the queue item, freed by core */ } zb_evt_t;
```
- Queue: one FreeRTOS queue, depth 32 items of `zb_evt_t`; `data` malloc'd (PSRAM) by the producer, freed by the core after dispatch. Queue full -> drop + counter `rxDrop`.
- Tasks: `zb_rx` (driver, prio 6, 4 KB, reads transport, parses frames, posts events); `zb_core` (prio 5, 8 KB, owns devices, interview, ZCL, timers via its own tick 100 ms); `zb_lib` (prio 3, 6 KB + TLS in PSRAM, HTTP fetches, posts `ZB_CMD_LIB_DONE`). MQTT/API never touch device structs: they call `zb_api_*` (copy-out JSON snapshot under a short mutex owned by core) or post a `zb_cmd_t`.
- Synchronous request/response inside the driver (SREQ/SRSP for ZStack) is the driver's business: a private semaphore, timeout 2 s.

## 2. Data model and storage (`include/zb_types.h`, `core/devdb.c`)

```c
typedef struct { uint16_t id; uint8_t type; } zb_attr_ref_t;
typedef struct { uint8_t ep; uint16_t profile, device_id; uint8_t n_in, n_out; uint16_t *in, *out; } zb_endpoint_t;
typedef struct zb_device {
  uint64_t ieee; uint16_t nwk; uint16_t manuf_code; uint8_t logical_type; /* 0 coord 1 router 2 end */
  uint8_t power_source; uint8_t interview; /* zb_interview_state_t */ uint8_t lqi; bool rx_on_idle, active, removed;
  uint32_t last_seen; /* unix s */ uint32_t joined;
  char name[48]; char manuf[33]; char model[33]; char fw[17]; uint32_t lib_hash; uint8_t lib_state; /* none,pending,ok,missing,generic */
  uint8_t n_ep; zb_endpoint_t *ep;
  struct zb_desc *desc;     // parsed library description (shared per lib_hash, refcounted), NULL = generic
  cJSON *options;           // per-device user options (overrides desc options)
  cJSON *state;             // last values by expose/property name (PSRAM)
} zb_device_t;
```
- Interview states: `NEW, NODE_DESC, ACTIVE_EP, SIMPLE_DESC, BASIC, LIBRARY, BIND_REPORT, DONE, FAILED`.
- Persist `/zb/dev/<ieee>.json`: `{"ieee","nwk","name","manuf","model","fw","mc","type","ps","joined","iv","lib":"<hash>","ep":[{"ep":1,"p":260,"d":256,"in":[0,6],"out":[25]}],"opt":{}}`. `state` is NOT persisted (except `persist:true` option per device). Network params in NVS key `zbNet` (channel, pan, extPan, key) written once after formation.
- Coordinator limit: `zbCfg.maxDevices`; join beyond the limit -> `leave` + event `limitReached`.
- RAM: ~0.6-1 KB per device in PSRAM; description cache shared.

## 3. Device library

### 3.1 Description file `/v1/<hash>.json` (one per manufacturer+model pair, minified)
```json
{"s":1,"m":"_TZ3000_abc","n":"TS011F","d":"Tuya smart plug","v":"Tuya",
 "e":[{"ep":1,"x":["switch","power","energy"]}],
 "p":[{"ep":1,"n":["status","powerOnStatus"]},{"ep":1,"n":["power","energy"]}],
 "a":[{"ep":1,"n":["status","powerOnStatus"]}],
 "b":[{"ep":1,"c":[6,2820]}],
 "r":[{"ep":1,"c":2820,"a":1291,"t":33,"min":10,"max":300,"ch":5}],
 "o":{"power":{"type":"sensor","unit":"W","class":"power"},"powerOnStatus":{"type":"select","enum":["off","on","previous"]}}}
```
Keys: `s` schema, `m/n` manufacturer/model (exact strings, for collision check), `d` description, `v` vendor, `e` exposes per endpoint, `p` property handler names, `a` action handler names, `b` bindings (cluster ids), `r` reportings (cluster, attr, ZCL type, min/max s, reportable change), `o` options (expose metadata: type/unit/class/min/max/step/enum, as in homed). Unknown handler names are ignored with a log line (`lib_state` stays `ok`, UI shows warning list).

### 3.2 `/v1/index.json`
`{"schema":1,"upstream":"<homed sha>","generated":"2026-12-12T00:00:00Z","minFw":"20261212","count":640,"h":["0a1b2c3d",...sorted]}`.
Schema rule: firmware supports `schema == ZB_LIB_SCHEMA` (1). Bigger schema -> generic mode + event `libraryIncompatible`. Schema change on server -> new prefix `/v2/` (old kept for old firmware).

### 3.3 Client (`library/libclient.c`, `include/zb_lib.h`)
- URL = `libUrl` + `/v1/` + file. GET with `If-None-Match` (ETag stored next to cache file, `/zb/lib/<hash>.etag`). 200 -> store, 304 -> keep, 404 -> negative cache 24 h (in RAM + `/zb/lib/neg.json`), 5xx/timeout -> backoff 1 -> 5 -> 30 min.
- Cache `/zb/lib/<hash>.json`, LRU limit 256 KB / 500 files; files referenced by joined devices are never evicted. Index refreshed once per day.
- Rate: max 1 request/s, one at a time (task `zb_lib`). TLS via crt bundle, `timeout 10 s`.
- Generic mode (no URL, 404, incompatible): exposes derived from in-clusters: 0x0006 switch, 0x0008 level, 0x0300 color, 0x0402 temperature, 0x0405 humidity, 0x0403 pressure, 0x0400 illuminance, 0x0406 occupancy, 0x0500 IAS, 0x0702/0x0B04 power/energy, 0x0001 battery. Description arriving later -> re-evaluate exposes + bind/report.
- API: `esp_err_t zb_lib_request(uint32_t hash, const char *manuf, const char *model); const zb_desc_t *zb_lib_get(uint32_t hash); void zb_lib_release(const zb_desc_t*); uint32_t zb_lib_hash(const char *manuf, const char *model);`

## 4. REST/SSE (`main/api.c` registers `zb_http_register(server)` from `components/xzg_zigbee/api/zb_http.c`)

All JSON, auth = same as other `/api` handlers. Errors: HTTP 4xx/5xx + `{"error":"text"}`. When mode=off every endpoint except `GET settings` returns 409 `{"error":"disabled"}`.

| Method + path | Request | Response |
|---|---|---|
| GET `/api/zigbee/status` | - | `{"mode":1,"state":"up"/"starting"/"down"/"error","adapter":"zstack","fw":"...","ieee":"00124b...","channel":11,"panId":"1a62","extPanId":"dddd...","permitJoin":0,"devices":12,"maxDevices":150,"lib":{"url":"...","state":"ok"/"off"/"error","cached":34},"rxDrop":0,"uptime":3600}` (permitJoin = seconds left) |
| POST `/api/zigbee/permit_join` | `{"time":180,"ieee":null}` (0 = stop; ieee = via one router) | `{"ok":true,"permitJoin":180}` |
| GET `/api/zigbee/devices` | - | `{"devices":[DEV,...]}` |
| GET `/api/zigbee/device?ieee=..` | - | DEV + `"ep":[...],"exposes":[EXP...],"state":{...},"options":{...},"warnings":[...]` |
| POST `/api/zigbee/device/rename` | `{"ieee":"..","name":"Kitchen plug"}` | `{"ok":true}` |
| POST `/api/zigbee/device/remove` | `{"ieee":"..","force":false}` (force = drop from DB without leave) | `{"ok":true}` |
| POST `/api/zigbee/device/reinterview` | `{"ieee":".."}` | `{"ok":true}` |
| POST `/api/zigbee/device/set` | `{"ieee":"..","ep":1,"values":{"status":"on"}}` | `{"ok":true}` |
| GET `/api/zigbee/settings` | - | ZCFG (saving: the common `POST /saveParams` with `pageId=13`, form fields = ZCFG keys, answer `ok`/`restart`, errors 400 text `badRequest`/`uartBusy`) |
| GET `/api/zigbee/map` | - | `{"ts":unix,"busy":false,"nodes":[{"ieee","nwk","type","name","online"}],"links":[{"from":"<nwk>","to":"<nwk>","toIeee","toType","lqi","rel","kind":"lqi"}, {"from","to","cluster","kind":"bind"}]}` (cached Mgmt_Lqi_req tables) |
| POST `/api/zigbee/map` | `{}` | `{"ok":true}`, starts a scan of the coordinator + all routers (sequential, 4 s timeout each) |
| GET `/api/zigbee/diag?ieee=..` | - | `{"binds":[{"ep","cluster","dst","dstEp"}/{"ep","cluster","group"}],"reporting":[{"ep","cluster","attr","status","type","min","max","change","src"}],"neighbors":[..],"libBinds":[..],"libReporting":[..],"ts":{"binds","reporting"},"busy"}` |
| POST `/api/zigbee/device/diag` | `{"ieee","op":"binds"/"reporting"}` read from the device; `{"op":"bind"/"unbind","ep","cluster","dst"?,"dstEp"?,"group"?}` (dst default = coordinator); `{"op":"report","ep","cluster","attr","type","min","max","change"}` | `{"ok":true}` (async, re-read with GET diag) |

Stage 4 additions: device detail also carries `exposes` (`key` = state key incl. `_<ep>`), `desc` `{hash,text,vendor}`, `options`, `online`, `manufCode`; DEV carries `online`. Devices persist their last `state` (`"st"` in `/zb/dev/<ieee>.json`, written at most once a minute). Traffic from a nwk missing in the DB triggers IEEE_addr_req and re-adds the device (flashing `littlefs.bin` erases `/fs_data/zb`!). Core: `ZB_CMD_GLUE` (JSON op for diagnostics), weak `zb_hook_zdo_rx`. SSE events are sent by `src/zb_glue.c` through `zb_sse_send()` (main: `events_send`).

`DEV = {"ieee":"..","nwk":"1a2b","name":"..","manuf":"..","model":"..","type":"router"/"end"/"coord","power":"mains"/"battery","lqi":120,"lastSeen":1765540000,"interview":"done","lib":"ok"/"generic"/"missing"/"pending","active":true}`
`EXP = {"name":"temperature","ep":1,"type":"sensor","unit":"°C","class":"temperature","access":"r"/"rw"/"w","min":..,"max":..,"step":..,"enum":[..]}`

REST layer (line C): one wildcard URI per method in `api/zb_http.c`; `main/zigbee_api.c` registers it behind the web login and backs `settings` with the `zbCfg` NVS config (partial object; unknown keys ignored; `restart:true` = the device reboots ~1 s after the response). While mode=off: 409 `disabled`. Other errors: `notReady` (503, config access missing), `notSupported` (501, core call not implemented yet), `notFound`/`badRequest`/`busy`/`timeout`/`failed` (404/400/409/504/500).
Core API called by the handlers (weak fallbacks in `api/zb_http.c` until line A defines them; declared in `include/zb_http.h`): `zb_core_permit_join(seconds, ieee)` (ieee 0 = whole network), `zb_core_rename(ieee, name)`, `zb_core_remove(ieee, force)`, `zb_core_reinterview(ieee)`, `zb_core_set_values(ieee, ep, values)`, `cJSON *xzg_zigbee_devices_json()` -> `{"devices":[...]}` (NULL = not available), `xzg_zigbee_device_json(ieee, &out)` -> the `device` object; return `ESP_ERR_NOT_FOUND / INVALID_ARG / INVALID_STATE / TIMEOUT` for the codes above.
Mock without hardware: `node tools/web/devserver.mjs mock-zigbee 3000` -> `http://localhost:3000/zigbee` (`tools/web/mocks/zigbee.mjs`, seed data `zigbee.json`; next to a real device: `?dev=mock-zigbee`).

SSE on `/events` (existing stream): `zb_status` (status object), `zb_device` (DEV), `zb_state` (`{"ieee","ep","values":{..}}`), `zb_event` (`{"event":"joined"/"interviewFinished"/"left"/"libraryMissing"/"limitReached","ieee":..}`), `zb_permit` (`{"permitJoin":n}`). One line JSON, no newlines (events_send contract).

## 5. MQTT (`mqtt/zb_mqtt.c`, `include/zb_mqtt.h`)

Base `T = mqttCfg.topic` (same as `main/mqtt.c`). QoS 0 unless noted.
- `T/zigbee/status` retained: `{"state":"up","adapter":"zstack","channel":11,"panId":"1a62","permitJoin":0,"devices":12}`.
- `T/zigbee/<ieee>/state` (retain = device option `retain`, default true): `{"status":"on","power":12.3,"linkQuality":120}`; multi-endpoint devices: keys suffixed `_<ep>` (`status_2`) as in homed.
- `T/zigbee/<ieee>/avail` retained `online`/`offline` (mains: offline after 10 min silence (poll basic first), battery: 25 h, per-device option `availTimeout`).
- `T/zigbee/<ieee>/set` JSON `{"status":"on"}` / `T/zigbee/<ieee>/set/<prop>` raw value. Subscribed as `T/zigbee/+/set` and `T/zigbee/+/set/+`.
- `T/zigbee/cmd/<name>` JSON: `permitJoin {"time":180}`, `remove {"ieee","force"}`, `rename {"ieee","name"}`, `reinterview {"ieee"}`, `bind {"ieee","ep","cluster","dst":"<ieee>"|group}`.
- `T/zigbee/event` (not retained): same objects as SSE `zb_event`.
- Removed device: clear retained `state`/`avail` and its discovery configs (empty payload).
- Disconnect: LWT of `T/status` already exists; zigbee avail topics are reported with `avty` list (`T/status` + `T/zigbee/<ieee>/avail`, mode all).

Discovery hooks (`include/zb_disc.h`): core calls `zb_disc_publish(const zb_device_t*)` after interview/library change and `zb_disc_remove(ieee)`; implementations `disc_ha.c` (line E) and `disc_homed.c` (stage 6) iterate `zb_expose_list(dev, cb)`, each `zb_expose_t {name, ep, type, unit, cls, access, min, max, step, enums}`; HA mapping: sensor->`sensor`, binary->`binary_sensor`, switch/`status` rw->`switch` (light if level/color), cover->`cover`, thermostat->`climate`, select->`select`, number->`number`, button actions->`button`. Topic `<haPrefix>/<comp>/<ieee>/<name>[_<ep>]/config`, `device.ids=["zb_<ieee>"]`, `via_device=systemCfg.deviceId`. Rate limit 5 configs/s via a queue in the zb_mqtt task.

## 6. Config (NVS key `zbCfg`, JSON like `bleCfg`; `main/zigbee_glue.c`)

```c
typedef struct { uint8_t zbMode; /*0 off 1 local*/ uint8_t zbAdapter; /*zb_adapter_type_t*/ uint8_t zbUart; /*0 tcp,1 uart1,2 uart2*/
  char zbUrl[64]; /* tcp://192.168.168.87:6638 when zbUart==0 */ uint32_t zbBaud; uint8_t zbChannel; /*11..26, 0 = auto(11)*/
  char zbLibUrl[128]; uint16_t zbMaxDev; uint8_t zbTxPower; } ZigbeeConfigStruct;
```
JSON keys = field names (`zbMode`, `zbAdapter`, ...), the same names are used by `/api/zigbee/settings` and the `/saveParams` form (ZCFG). Changing mode/adapter/uart/url/channel -> restart required; libUrl/maxDevices live. Discovery has no zbCfg keys: enable and prefix come from the MQTT page (`mqttCfg.discovery`/`haPrefix` for HA, `mqttCfg.homed`/`homedPrefix` for HOMEd retained `<prefix>/custom/zb_<ieee>`), polled live, so saving the MQTT page re-sends or clears the retained configs without a reboot; old zbCfg keys `zbHaDisc`/`zbHomedDisc`/`zbHaPrefix`/`zbHomedPrefix` are ignored.
Interaction with `uarts.c`: when `zbMode==1 && zbUart==N`, `uarts.c` skips `start_one()` for UART N (no TCP 6638 server, no mtbridge/USB bridge for it); the glue installs nothing itself, the transport `uart.c` installs the driver with UartConfig pins/baud of that UART and reuses `zb_ctl` for RST/BSL. Hook: `bool zigbee_glue_owns_uart(int n)` (returns false when OFF) called at the top of `start_one()`. With `zbUart==0` (remote tcp) nothing local changes, bridge keeps working.
Port mode (UART page, 2026-12-13): the existing "Port" select `uart{n}Usb` (0 network bridge, 1 USB bridge = `workMode`) got value 2 =
local Zigbee coordinator. It is NOT stored separately: GET derives it from `zigbee_glue_owns_uart(n)`, POST `/saveParams` pageId=3 with 2 sets
`zbMode=1, zbUart=n` (channel 11 if auto, forget zbNet, restart); switching that UART back to 0/1 sets `zbMode=0`. Old configs (zbMode 1 +
zbUart n) show mode 2 without migration. Errors: both UARTs 2, UART not configured, or USB+Zigbee on one UART -> 400 text;
`/saveParams` (pageId 13) with zbUart n while `workMode==n` or UART n has no pins -> 400 `uartBusy`. `zbUart==0` (tcp) leaves port modes alone.
`uart{n}Usb` GET also carries `zbAvail` 1 in zigbee firmware (UI shows the option). Root status fields: docs/DASHBOARD.md.
Start: `zigbee_glue_start()` in `main.c` after network+MQTT start (like `bt_proxy_glue_start`). Web settings page: `/zigbee` (line C) reads `GET /api/zigbee/settings` and saves through the common `/saveParams` (pageId 13, like every other page).

## 7. Work lines and file ownership

| Line | Scope | Owns (writes) |
|---|---|---|
| A | ZStack driver, tcp/uart transport, network start/permit, ZDO, interview, devdb, core task/queue | `components/xzg_zigbee/{transport,adapter,core}/*`, `src/zb_core.c`, `include/zb_adapter.h`, `include/zb_types.h` (additive) |
| B | library client + `tools/zigbee/dbgen.py`, `tools/zigbee/dbserve.py`, CI workflow | `components/xzg_zigbee/library/*`, `include/zb_lib.h`, `tools/zigbee/*`, `.github/workflows/zigbee-db.yml` |
| C | web page on mocks + REST/SSE glue | `websrc/html/zigbee.html`, `websrc/js/zigbee*.js`, `tools/web/mocks/zigbee*`, `components/xzg_zigbee/api/*`, nav entry; one-line hook in `main/api.c` |
| D | properties/actions handlers, ZCL helpers, MQTT state/set/cmd | `components/xzg_zigbee/{handlers,zcl}/*`, `mqtt/zb_mqtt.c`, `include/zb_handlers.h`, `include/zb_mqtt.h`; one-line hook in `main/mqtt.c` |
| E | HA discovery | `components/xzg_zigbee/mqtt/disc_ha.c`, `include/zb_disc.h` |
| contracts | this file, Kconfig, CMakeLists, `main/zigbee_glue.*` | changes only via a PR to this file |

Shared files (`main/api.c`, `main/mqtt.c`, `main/uarts.c`, `main/main.c`, component `CMakeLists.txt`): one-line hook each, add own sources to CMakeLists only in your own `if` block line; rebase before PR.

## 8. Acceptance checklist

- Phase 1 (this branch): [x] S3 build ON and OFF pass; [x] OFF: no zigbee symbols in the map (bin 1505936 vs 1505920 before = version-string delta only); ESP32 reconfigure ok, option hidden; [x] contracts + skeleton committed.
- Stage 1 PoC (A+B+D): S3 -> `tcp://192.168.168.87:6638` forms the network; `permit_join` 180 s; relay + temperature sensor join; interview DONE; `T/zigbee/<ieee>/state` shows `status`/`temperature`/`battery`; `set {"status":"on"}` switches the relay; description fetched from `http://192.168.168.91:8099/v1/<hash>.json` and served from cache after reboot.
- Stage 2 MVP: bind/report/poll; reboot without re-pairing; generic mode with library unreachable; 30 devices 7 days; maxDevices enforced; uart mode frees 6638 for that UART only.
- Stage 3 HA: every expose appears in HA (.84), availability works, removal clears configs, ≤5 configs/s.
- Stage 4 Web: `/zigbee` works on mocks (dev server) and on the device without MQTT; SSE live values; rename/remove/reinterview/permit join; settings round-trip.
- Stage 5 CI DB: nightly dbgen, index + files, collision and unknown-handler report.

## Plain ESP32 + local UART coordinator (measured 2026-12-13, olizig87 .87, ESP32-D0WD-V3 4 MB, no PSRAM, CC2652P7)
- Build: `idf.py -B build-e32zb -D IDF_TARGET=esp32 -D SDKCONFIG=build-e32zb/sdkconfig -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.zb4mb" build`.
  Overlay `sdkconfig.defaults.zb4mb`: CONFIG_XZG_ZIGBEE=y + `partitions_4mb_zb.csv` (one 3.125 MB app slot, no app1 =
  no web app OTA; nvs/otadata/littlefs/coredump at the partitions.csv offsets, so NVS and web FS survive the switch).
- App sizes: ESP32 no zigbee 1 485 920 B; ESP32 + zigbee 1 582 176 B (+96 KB) = 0x182460, which still fits the
  standard 0x190000 OTA slot (56 KB / 3.4 % free): the special layout is only needed once the app grows further.
  S3 + zigbee 1 603 168 B, S3 without 1 506 176 B.
- Heap (getRootData espHeapSize/Used, KB, same firmware, after start): zbMode 0 = 244/115 (129 KB free);
  local coordinator on UART1 with 0 devices = 244/191 (53 KB free) -> zigbee costs ~76 KB of internal RAM.
  Without PSRAM the device table is internal heap: CONFIG_XZG_ZIGBEE_MAX_DEVICES caps zbMaxDev (64 without SPIRAM, 400 with).
- Transport: zbUart 1|2 = local UART of the board (pins/flow control from the hw config, zb_ctl RST pulse as hard reset,
  `zstack: hard reset: reset ind`), 115200; uarts.c starts no 6638 bridge on that UART (checked: 6638 closed in local mode,
  open again after zbMode 0). Mode changes over /saveParams need a restart (RESTART_KEYS).
- Caveat seen on hardware: an ESP without its own NVS "zbNet" re-forms the network even if the adapter NV holds one
  (CC2652 network 3a49 was replaced by a3a0); moving a radio between coordinators loses the network unless zbNet moves too.

## EZSP adapter (`adapter/ash.[ch]`, `adapter/ezsp.c`; mechanism ported from homed `ezsp.cpp`)
- Supported: ASH v2 (RST/RSTACK, DATA/ACK/NAK, randomisation, CRC, retransmit), EZSP legacy version handshake, then extended frames (frame control 2 bytes); the status is 1 byte before v14 and 4 bytes from v14. Replies are frames with the response bit and no callback bits (0x18) with the request's sequence (as homed `parsePacket`); everything else is a callback.
- Startup as in homed: config values and policies (homed values), concentrator HIGH_RAM, source route discovery, endpoints 1 (HA) and 242 (GP), networkInit. Adopt the network on the NCP when no zbNet is set; a new network is formed only on an explicit command (setInitialSecurityState + formNetwork, STACK_TOKEN_WRITING on).
- Permit join: transient key ZigBeeAlliance09 (addTransientLinkKey before v13, importTransientKey from v13) + TRUST_CENTER policy 0x0003, then permitJoining; ZDO goes out through sendUnicast from endpoint 0 to endpoint 0, profile 0, options RETRY|ROUTE_DISCOVERY|ADDRESS_DISCOVERY (homed `unicastRequest`).
- registerEndpoint: endpoint, profile, device, appFlags, inCount, outCount, then the in list and the out list. Re-forming: leaveNetwork, wait for stackStatus NETWORK_DOWN (0x91), then setInitialSecurityState + formNetwork (otherwise 0x70 INVALID_CALL). setSourceRouteDiscoveryMode returns a time, not a status.
- Callbacks handled: stackStatusHandler, trustCenterJoinHandler, incomingMessageHandler (header 19 B before v14, 31 B from v14 with ieee/timestamp), messageSentHandler (17 B / 21 B with a 4-byte status first); parsers `ezsp_parse_incoming/ezsp_parse_sent` in ash.h, golden tests in tests/zigbee/test_ezsp.c.
- Versions: v19 (EmberZNet 9.1.0, Sonoff Dongle-M .82, TCP): checked on S3 .80: form ch20, permit join, full interview of a router (MindY Leleka AQ1), generic exposes/state, binds to the coordinator, attribute reports, reboot resumes the network without re-pairing. v13 (EmberZNet 7.4.5.0, ZB-GW03 .86, TCP): checked with the host harness: reset/version, endpoints, leave + form ch25, permit join open/close; device interview on v13 not yet checked (needs a device in pairing mode).
- v13 (EmberZNet 7.4.5.0, ZB-GW03 .86, TCP): checked on S3 .80: form ch25, permit join, full interview of the Leleka AQ1, generic state (co2/temperature/humidity/pressure), bind + configure reporting (status 0), MQTT `XZG-80/zigbee/<ieee>/state|avail`, web /zigbee table + map (LQI table), reboot resumes the network, HA/HOMEd discovery publish + clear. Real v13 frames are golden tests in `tests/zigbee/test_ezsp.c`.
- Switching the radio (zbAdapter/zbUart/zbUrl) drops the saved zbNet (`zb_core_forget_network`): the next start adopts the network the new NCP holds, so two NCPs keep their own networks (before: the previous radio's params did not match -> re-form). The device list is shared; devices of the other network go offline by availability.
- Limits: no multicast/group tables beyond homed's, no NCP firmware update, no source-route table export; the TCP bridge allows one client on 6638.

## 9. Groups (`core/groups.c`, `include/zb_groups.h`; mechanism of homed `groupRequest` / `restoreGroups` / `groupAction`)
- Storage: membership is kept per endpoint in devdb (`"g": [ids]` of the endpoint, homed `Endpoint::groups()`); group ids + names in `<fs>/zb/groups.json` (`{"groups":[{"id","name"}]}`, homed group.json). Id 1..0xFFF7.
- Membership changes are ZCL Groups (0x0004) requests to the endpoint (add / remove / removeAll / view / membership, `zcl_build_group`); devdb changes only on the device answer. `force` drops it locally (device gone). Mains devices get their groups re-added 10 s after a rejoin (restoreGroups).
- A group is published like a device: id `group_<id>` (synthetic IEEE `0x02000000_0000xxxx`), MQTT `<topic>/zigbee/group_<id>/state|set|avail`, HA/HOMEd discovery with exposes = intersection of the members' writable exposes; state follows the last member report, availability = any member online.
- Commands to a group: APS multicast, dst endpoint 0xFF (`zb_core_send_group` -> `zb_aps_tx_t.group`): ZStack `AF_DATA_REQUEST_EXT` addrMode 1 (group), EZSP `sendMulticast` (v14+ layout with broadcast address/alias for v14+).
- REST: `GET /api/zigbee/groups[?id=N]`; `POST /api/zigbee/groups {"action":"create","id","name"?}` (existing id = rename), `{"action":"delete","id"}` (= `DELETE ?id=N`), `{"action":"member","id","ieee","ep","cmd":"add|remove|removeAll|view|membership","force"?}`, `{"action":"set","id","values":{..}}`. Answers `{"ok",...,"error"?}` like the device actions.
- Web: tab "Groups" on /zigbee (create/delete, members, controls of the group exposes) and tab "Groups" in the device card (membership per endpoint).
