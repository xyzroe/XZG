# AGENTS.md — XZG_esp-idf

Guide for AI agents and humans working on this repo. Keep it current when you change build, env or structure.

## What this is
Rewrite of the XZG Zigbee/serial gateway firmware (sibling repo `../XZG`, Arduino + PlatformIO, upstream
`github.com/xyzroe/XZG`) in plain C on **ESP-IDF v6.1**, target `esp32`. Not a git fork: own repo, remote `origin` = `github.com/xyzroe/XZG_esp-idf` (branch `master`), pushing is allowed.
Push credential tip: the global osxkeychain helper can return a stale token (403); reset the chain inline:
`git -c credential.helper= -c credential.helper='!f() { echo username=xyzroe; echo password=$GH; }; f' push origin master` with the PAT in `$GH` (never write it to a file). Web UI originates from XZG `src/websrc`, but has diverged (UARTs/Logs/MT pages, no Security page).

Status and remaining work: **[docs/PORT_SCOPE.md](docs/PORT_SCOPE.md)** (module table, components, critical path).
Hardware for tests: **[docs/TESTBENCH.md](docs/TESTBENCH.md)** (devices, ports, flash + health-check procedure).
Heap budget: **[docs/HEAP_ANALYSIS.md](docs/HEAP_ANALYSIS.md)**. Flash size: **[docs/SIZE_ANALYSIS.md](docs/SIZE_ANALYSIS.md)**. Radio plan: **[docs/RADIO_SUPPORT_PLAN.md](docs/RADIO_SUPPORT_PLAN.md)**.
Flashing test devices is allowed whenever needed (user said so); keep TESTBENCH.md state log current.

## Environment (macOS, Apple Silicon) — read first
- Everything must be **native arm64**. `/usr/local/bin` is Intel Homebrew (x86_64 bash/cmake/ninja/python3.12/git):
  if it is on PATH, IDF tools and the Python venv get installed/run under Rosetta and break (`incompatible architecture`).
- Always enter the env via:
  ```bash
  arch -arm64 /bin/bash -c '. tools/idf_env.sh && idf.py build'
  ```
  `tools/idf_env.sh` sets a clean PATH (Python 3.13.3 framework, Node 20.18.3 arm64 from nvm) and sources
  `~/esp/v6.1/esp-idf/export.sh`.
- ESP-IDF 6.1: `~/esp/v6.1/esp-idf`, tools in `~/.espressif` (venv `python_env/idf6.1_py3.13_env`).
  Reinstall (only if broken):
  `cd ~/esp/v6.1/esp-idf && env -i HOME=$HOME PIP_NO_CACHE_DIR=1 PATH=/Library/Frameworks/Python.framework/Versions/3.13/bin:/usr/bin:/bin:/usr/sbin:/sbin arch -arm64 /bin/bash ./install.sh esp32`
  then `python $IDF_PATH/tools/idf_tools.py install cmake ninja`. Verify with `lipo -archs`.
  Never run `./install.sh` directly (its `#!/usr/bin/env bash` picks the x86 bash).
- Node for the web build: nvm `v20.18.3` or `v18.17.0` are arm64; other nvm versions are x86_64.
- Older IDFs (`~/esp/v5.4.1`, `~/esp/v5.5.1`) still exist with py3.13 venvs; not used by this project.

### Intel Mac (x86_64) variant
The notes above assume Apple Silicon. On an Intel Mac there is no Rosetta issue, but the tools differ:
- ESP-IDF v6.1.1 in `~/esp/v6.1.1`; Python 3.14 from MacPorts through a private `~/esp/pybin/python3` symlink; cmake/ninja via
  `python $IDF_PATH/tools/idf_tools.py install cmake ninja` (the plain install does not fetch them).
- Env helper (not in the repo): `env -i HOME=$HOME /bin/bash -c '. ~/esp/idf_env_x64.sh && idf.py build'`; Node 26 runs the gulp web build fine.
- Long builds must run as a background process of the calling tool (nohup children get killed).
- A build touches `dependencies.lock`; do not commit those changes. Web tools: `npm ci` with the committed `tools/web/package-lock.json`.
- Web sources are built into `fs_data/` only at CMake configure time: after editing `websrc/` run `idf.py reconfigure build`, a plain `build` ships the old UI.
- Dev-server mock: `XZG_MOCK=<dir> node tools/web/devserver.mjs ...` serves `<dir>/<path>.json` for GET (e.g. `/partinfo` -> `<dir>/partinfo.json`) when the device lacks an endpoint.
- Visual check of a page (headless Chrome via DevTools, real time, works with SSE; prints JS errors): `node tools/test/shot.mjs http://<ip>/ /tmp/x.png 8`.
## Web UI work: MANDATORY dev-server workflow (user rule, 2026-11-28)
When only `websrc/` changes (no C code), **never rebuild + flash the device per iteration**. Instead:
1. `node tools/web/devserver.mjs <device-ip> 3000` (run in background, e.g. `nohup ... &`) - serves `websrc/` straight from disk (no gulp, no gzip, no flashing), live-reloads the browser on every file change, and proxies `/api`, `/saveParams`, `/events`, `/log-stream`... (everything that is not a static file/page route) to the real device, streaming, so SSE works.
2. Iterate against `http://localhost:3000/<page>`; screenshot with `node tools/test/shot.mjs http://localhost:3000/<page> /tmp/x.png 6` (headless Chrome prints JS errors).
3. Only when the web part is final: ONE `idf.py reconfigure build` + flash (littlefs) to confirm on the device. Flash for C changes only.
New page routes: the devserver serves the loader for any `/[a-z]+` path; paths with `-` or `/` fall through to the device.
Briefs for web subagents must say this explicitly (a free-model child cannot flash, but must use the devserver + screenshots, and must verify the i18n key nesting in en.json, e.g. `p.lg`, not `p.hw.lg`).
- Host unit test for the pure logic: `cc -I main -o /tmp/logic_test tools/test/logic_test.c && /tmp/logic_test`.
- Host test of the pin table and pin check (`main/pins.c`, ASan, every profile of `websrc/boards/boards.json`): `tools/test/board_pins_test.sh`.
- Host unit test for the boot gate decision (`main/utils/bootgate_logic.h`): `cc -I main -o /tmp/bootgate_test tools/test/bootgate_test.c && /tmp/bootgate_test`.
- Host unit test for the radio protocol helpers (ZNP / TI BSL / ASH): `cc -I main -o /tmp/radio_test tools/test/radio_test.c && /tmp/radio_test`.
- Radio identity: `curl -s 'http://<ip>/api?action=1&param=radioInfo'` (role per UART on the UARTs page; Raw = no firmware traffic).
  Control lines: `curl -s 'http://<ip>/api?action=1&param=pinState'`; sequences come from the role table in `main/zb_ctl.c`.
- Bridge check on a TI gateway: `python3 tools/test/bridge_test.py <ip> [--bsl]`; speed before/after a build change: `python3 tools/test/bridge_bench.py <ip>` (ZNP ping, HTTP latency). Known: `--bsl` gets no autobaud reply on OLIZIG (2026-12-01, with and without `-Os`), open.

## Build
- `idf.py build` (via env above). CMake first runs `tools/web/build_html.py` → gulp → gzipped web files in `fs_data/`
  → `littlefs_create_partition_image(littlefs ../fs_data FLASH_IN_PROJECT)`. Create `tools/web/.no_web_update` to skip the web build.
- Release variants: `tools/build_variant.sh <esp32|esp32s3>-<4mb|8mb|16mb>[-octal]` or `esp32-4mb-solo` builds into `build-<variant>/`; suffix `-minimal` (e.g. `esp32-4mb-minimal`) = no local coordinator: `XZG_NO_COORDINATOR=1` makes the component manager skip `xzg_zigbee_coordinator`, only `xzg_radio_component` (radio detection/flashing) is fetched. Tables, loader slot, `persist`: docs/PARTITIONS.md. Plain `idf.py build` = esp32-4mb.
- Outputs: `build/XZG_esp-idf.bin` (app, built with `-Os`), `build/littlefs.bin`.
- Config: `sdkconfig.defaults` is the source of truth (flash DIO 40 MHz, 4 MB unless `sdkconfig.flash8`/`sdkconfig.flash16` is added, ETH, IPv6,
  httpd limits, UART ISR in IRAM). `sdkconfig` is generated and git-ignored; after editing defaults: `rm sdkconfig && idf.py reconfigure` (a stale `sdkconfig` silently ignores changed defaults). Size choices: `-Os`, TLS client kept (https/mqtts/wss planned), cert bundle = common roots (CMN), Wi-Fi Enterprise off; asserts keep their text.
- Managed components (`main/idf_component.yml`, lock in `dependencies.lock`): littlefs 1.23.x, zlib 1.4.x,
  mqtt 1.1.x, cjson 1.7.x, lan87xx 1.1.x (IDF 6 moved MQTT, cJSON and PHY drivers out of core).
- `-Werror` is on for warnings like deprecated macros / type-limits — fix, don't silence.

## Layout
- `main/main.c` — app_main: NVS → LittleFS (`/fs_data`) → configs → device name (`systemCfg.deviceId`, empty = XZG-XXXX from the MAC) → hw config (autodetect if
  `status == HW_UNKNOWN`) → Ethernet → Wi-Fi STA + AP fallback → web server → mDNS → 1-Wire.
- `main/board.c` — board table `websrc/boards/boards.json` (copied minified to `fs_data/boards.json`), hw config ⇄ JSON
  (same shape in NVS key `hw-config`), autodetect. Status: 0 unknown, 1 auto, 2 confirm (several matches, candidates in
  NVS `hw-cand`), 3 manual, 4 user. Status 2/3 → web UI redirects to `/hardware` until the user saves.
  *Detect again*: all PHYs are switched off before the first probe, the board selected before wins if it still matches (`board_pick()`).
  Nothing matched, or the match has no Ethernet PHY that answers while the old profile has: the old profile stays (`board_keep_old()`), status 3 (nothing matched) or 2.
  A picked board or a new autodetect keeps the UART port modes (local Zigbee, USB) of the user, unless the profile has its own
  `mode` (ESP-Thread-BR-S3: 2) or the port cannot do it (`board_apply()`, rule: `port_modes_pick()` in `utils/logic.h`).
- `main/zigbee_glue.c`, `main/zigbee_api.c` — local coordinator (component `xzg_zigbee_coordinator`; radio detection and flashing: component `xzg_radio_component`, `main/radio_flash.c`). The network the radio holds is never replaced on its
  own; `zbChannel` follows it. `/saveParams` pageId 13 also takes `zbPanId`, `zbExtPanId`, `zbNetKey` (hex, empty = generated; used when the radio has no
  network) and `zbNewNet=1` (the user confirmed to overwrite the network). They are kept in the component's NVS `zbNet`, read back with `GET /api/zigbee/network`.
- `main/ir_glue.c` — infrared (component `xzg_ir_component`, `CONFIG_XZG_IR`): pins `misc.irTx/irRx` of the hw profile, NVS `irCfg` (page 14), `/api/ir/*`, presets in `/persist/ir`.
  `main/mqtt_join.h` joins IR messages longer than the MQTT buffer (host test `tools/test/mqtt_join_test.c`). User docs: `docs/IR.md`. Page without hardware: `node tools/web/devserver.mjs mock-full 3000` -> `/ir`.
- `main/ota.c` — `POST /update` raw body, app or LittleFS image detected by content. `main/net_mdns.c`, `main/temp1w.c`.
- Device name: only `systemCfg.deviceId` (Device ID card on General). It is used by mDNS, DHCP hostname, AP SSID, MQTT/HA, BLE proxy node name. No `hostname` field exists. JSON keys come from the config serializers (no hand-written copies); no legacy/compat code: devices are re-flashed constantly.
- `main/bootgate.{c,h}` — boot gate (#327): BLE proxy/parser and the Zigbee coordinator start after the boot TLS work (release check, loader/certs, language) or at a hard deadline (150 s); one TLS session at a time (`bootgate_tls_begin/end`); log lines `bootgate: <step> free= block= min=`.
- `main/ble_glue.{c,h}` + external component `xyzroe/xzg_ble_component` — Bluetooth (NimBLE), one role at a time (`bleRole` in NVS `bleCfg`, page 12 `/ble`, a change restarts): off (memory given back), ESPHome-compatible proxy (API server :6053 plaintext or Noise, GATT client), or parser (`CONFIG_XZG_BLE_PARSE`: sensors, buttons, scales, beacons to MQTT; `/api/ble/*`, devices with their keys in `/persist/ble`, also in the backup as `bleDevices`). `bleEnbl` is the old switch, only read. User page: `docs/BLE.md`; contract, host tests and the test advertiser are in the component (`docs/BLE_INTERFACES.md`, `host_test`, `py_test`, `tools/advertiser`).
- `new-dash/` — dashboard prototypes (not built into the firmware).
- `main/config.{c,h}` — config structs (hw/system/network/mqtt/vpn) stored as JSON blobs in NVS.
- `main/eth.c` — `eth_probe()` (driver install = PHY ID check, then uninstall) and `eth_start()`; PHYs: LAN87xx, IP101,
  RTL8201, DP83848, KSZ80xx, generic. `main/wifi.c` — STA, AP (`apMode` 0 fallback / 1 always on / 2 bridged to ETH), scan. Bridge: `eth.c` builds br0 (ETH port + AP port), the IP lives on br0.
- `main/webserver.c`, `main/api.c` — esp_http_server (stack 10 KB); static gz files, `/api?action=…`, `/saveParams`, SSE `/events`; CPU load via `chip_cpu_load()` (`espCpu`).
- `main/fsapi.c` — file manager API `/fs/list|get|put|del|mkdir` (root `/fs_data`), UI on Tools → Debug. The legacy `API_GET_FILELIST/FILE/DEL_FILE` actions are gone.
- `main/netlog.c` — runtime-configurable log sinks (UDP / TCP client / HTTP POST / MQTT / SSE `/log-stream`), Logs page; `main/mqtt.c` — MQTT + HA/HOMEd discovery, `mqtt_suspend` in flash mode.
- `main/uarts.c` — UART ↔ TCP bridge (select() server, stats, USB mode); `main/zb_ctl.c` — radio reset/BSL pins per UART, sequences per role (one table), manual pin control; `main/radio_info.c` — per-UART radio identity cache (ZNP `zbprobe.c`, TI BSL `zb_bsl_ti.c`, EZSP `zbprobe_ezsp.c`); `main/per.c` — button, LEDs, night mode; `main/timesync.c` — SNTP, time zone, night scheduler; `main/events.c` — SSE `/events`; `main/utils/logic.h` — pure helpers with a host test. Plan for other radios: `docs/RADIO_SUPPORT_PLAN.md`.
- `main/wg.c` — WireGuard client (`fugo101/wireguard_lwip`): task waits for SNTP + IP, then `netif_add` in the lwIP thread (`tcpip_callback`), endpoint socket bound to the uplink netif; status in the root JSON (`wgInit`/`wgConnect`). Needs `CONFIG_ESP_NETIF_BRIDGE_EN` + `LWIP_NUM_NETIF_CLIENT_DATA=1` (sdkconfig.defaults), otherwise esp_netif's netif callback crashes on the foreign netif.
- `main/settings.c` — one table of all settings groups (config struct ↔ NVS JSON blob): generates `load<Name>Config()` / `save<Name>Config()`, loads all at boot, and is what backup and restore walk. A new settings group = one row there (+ the two prototypes next to its struct); never call `saveJsonToNvs()` for settings elsewhere.
- `main/backup.c` — `GET /backup` (every group of `settings.c` as one JSON file) and `POST /restore` (groups written back, missing ones erased = defaults, reboot; IP lists that would block the restoring browser are switched off); UI on the Tools page. Host test: `tools/test/restore_test.sh`.
- `main/partmgr.c` — Tools → Debug: `GET /partinfo` (core dump summary + app slots), `GET /coredump.bin`, `POST /coredump/erase`, `POST /app/boot?label=loader` (needs the header `X-Confirm: loader`); core dump goes to the `coredump` partition (sdkconfig.defaults), decode with `idf.py coredump-info -c coredump.bin`.
- `main/pins.c` — one table of all GPIOs of the hardware profile: defaults, stored / boards.json form, Hardware page fields and the only pin check (chip limits, flash/PSRAM, clashes; what the running config already has stays savable). The page asks it on each change (`/saveParams` with `check=1`, nothing saved). A new pin = its field in the config struct + one row there + its list in `hardware.html`.
- `main/utils/` — fs, json helpers, network, common (macros, helpers). `main/chip.{c,h}` — chip family/model/features/GPIO map, die temperature (`tempOffset`), CPU frequency/load, API param `chip`.
- `main/captive.{c,h}` — captive-portal DNS + redirect on the AP; `main/timesync.c` SNTP + time zones; `main/events.c` SSE `/events`; `main/per.c` button/LEDs/night mode.
- LEDs (#420, design in `docs/HW_SETTINGS_DESIGN.md`): up to three LEDs, `misc.ledPwr` / `ledMode` / `led3` = LED 1 / 2 / 3 (old key names kept), `misc.ledRgb` 1 = one RGB LED (green / blue / red). What they show is an event table, pure logic in `main/utils/led_logic.h` (host test `tools/test/led_logic_test.c`): 11 events (id = blob position, append-only; priority is a separate table), one byte per event = LED bits 0-2 | pattern << 3. Stored in NVS blob `ledCfg` (group in `settings.c`, backup `"ledCfg":{"v":1,"rgb":0,"rows":"<hex>"}`); no blob or a mode mismatch = defaults of the current mode. Page 1 API: `ledTbl`, `ledTblDef`, `ledEvs`, applied without restart. Above the table: Find device (`cmd=6&led=all&act=3`, 10 s) -> night / click-off -> `disableLed*` -> identify -> manual toggle. The UART select pin (`misc.uartSel`) is no setting any more: `main.c` holds it at `!uartSelPlr` (radio on the ESP).
- `websrc/js/zbimg.js` is generated by `tools/web/zbimg.mjs` (device model -> picture name of zigbee2mqtt.io for the cards of `/zigbee`; usage in the file header); rerun it after the device library `ddb` grew. Pictures are loaded by the browser, never through the device.
- `websrc/` web sources (edit here), `fs_data/` generated, `tools/web/` gulp + `devserver.mjs` (see Web UI work).
- `tools/build/` scripts copied from XZG (PlatformIO-oriented, mostly unused here). `tools/test/` hardware test helpers.
- Add a board: append to `websrc/boards/boards.json` (pins -1/absent = unused, `logo`/`css` = LittleFS path or URL). `uart1.baud` = speed/9600 (probed first), `uart1.rstPlr`/`bslPlr` = active level of the RST/BSL line (default 0; Sonoff Dongle-M has `bslPlr` 1: HIGH enters the Gecko bootloader). Autodetect (`zb_autodetect.c`) scans ZNP/EZSP bauds, recognises the Gecko bootloader menu and finds an inverted BSL by itself; the NCP answers an ASH RST only ~1.2 s after its restart (long probe window).

## Conventions
- Web UI naming (#274): anything used by more than one protocol page, or protocol-neutral by nature (device cards, tiles,
  controls, climate, dialogs, chips, snackbar, icons, escaping, DOM patching), lives in `websrc/js/ui.js` with neutral names:
  `ui*` = generic helpers (`uiEsc`, `uiIcon`, `UI_ICONS`, `uiSetHtml`, `uiSnack`), `dev*` = device UI (`devSwitch`, `devSelect`,
  `devSeg`, `devTile`, `devChip`, `devTab`, `devClimateCard`, `devClimatePanel`); CSS `dev-*` (cards, controls), `devd-*`
  (device dialog), `.dev-ui` scope and `--ui-*` theme variables. `zb*`/`ir*` (and `zb-*`/`ir-*` classes, `#zb*`/`#ir*` ids)
  only for Zigbee-only / IR-only code and API paths. A new protocol page maps its devices into the `dev*` data, never copies them.
- C, ESP-IDF APIs only (no Arduino). Log with `ESP_LOGx`; `LOG_TAG()` macro gives `task | func`.
- Commit with Conventional-style messages (`feat:`, `fix:`, `docs:`, `perf:`); push to `origin/master` when asked/needed.
