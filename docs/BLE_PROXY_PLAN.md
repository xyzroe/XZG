# BLE proxy component plan (ESPHome Native API, NimBLE)

Goal: IDF component `components/esphome_ble_proxy` that makes the board look like an ESPHome Bluetooth proxy to Home Assistant
(raw advertisements + GATT connections), with settings card, filters and a live web dashboard. Feature level close to
fl4p/nimble-ble-proxy-esphome.

## Rules
- Clean-room: protocol from `api.proto` of **aioesphomeapi (MIT)** + developers.esphome.io. Do NOT read or copy code of fl4p/nimble-ble-proxy-esphome
  (no licence) or knkaiser/BentuinoESPHomeAPI (AGPL). yuzi-co/btproxy (MIT) may be read for behaviour.
- Component is self-contained: no includes from `main/`. Glue lives in `main/ble_proxy_glue.c`. Component licence MIT.
- Pure-C modules are host-testable (`host_test/`, plain `cc`), no IDF needed. Only ble_scan/ble_gatt/api_server need the board.
- Pure parts must not call malloc in hot paths; fixed pools; every buffer bounded (ESP32: ~168 KB free heap, NimBLE takes 40-60 KB).
- Only ESP32 classic (BLE 4.2): legacy advertising + scan response, no Coded/2M PHY. Radio shared with Wi-Fi: prefer Ethernet.
- Everything is optional: `apMode`-like switch `bleProxyEnable` (default off); driver and NimBLE start only when on.
- Web: use `node tools/web/devserver.mjs <ip> 3000` for UI, never flash per UI iteration. Settings card like other pages (all settings on the card).

## Layout
```
components/esphome_ble_proxy/
  CMakeLists.txt Kconfig idf_component.yml LICENSE README.md
  include/esphome_ble_proxy.h      public API
  src/pb.[ch]                      protobuf wire codec (varint, fixed, length-delimited), bounded
  src/api_msgs.[ch]                encode/decode of the used messages (ids/fields from api.proto)
  src/frame.[ch]                   plaintext framing 0x00|len|type|body ; noise frames 0x01
  src/noise.[ch]                   Noise_NNpsk0_25519_ChaChaPoly_SHA256 (mbedtls)
  src/api_server.[ch]              TCP :6053, up to N clients, hello/connect/device info/list entities/ping/subscribe
  src/entities.[ch]                scan switch, active-connections sensor, uptime...
  src/ble_filter.[ch]              MAC allow/deny, RSSI floor, dedupe window, rate limit, batch packer
  src/ble_scan.[ch]                NimBLE observer, raw adv -> filter -> batch
  src/ble_gatt.[ch]                connection slots, services, read/write/notify, cache, pair/unpair
  host_test/                       Makefile + tests for pb/frame/msgs/noise/filter
  py_test/                         aioesphomeapi client checks (venv), fake-adv injection test
main/ble_proxy_glue.c              config (NVS), /api params, SSE stats, start/stop
websrc/html/ble.html               settings card + dashboard
```

## Settings (card `ble.html`, saved via /saveParams, key prefix `ble`)
bleEnbl, bleName (mDNS/API name), bleKey (Noise key base64, empty = plaintext), bleMode (0 passive / 1 active), bleScanInt, bleScanWin,
bleMaxConn (1..4), bleMaxCli (1..4 API clients), bleRssiMin, bleDedupMs, bleRateMax (adv/s), bleAllow / bleDeny (MAC lists),
bleBatchMs. Status JSON: advRate, advDropped, clients, connUsed, heapMin.

## Waves (each task = one agent, own files, no overlap; agents do NOT commit, parent commits)
Wave 1 (host only, parallel): T1 pb codec, T2 spec doc from api.proto, T3 filter+batch packer, T4 python test env + client scripts,
  T5 settings struct/JSON/ble.html card with devserver mock.
Wave 2 (needs T1+T2): T6 api_msgs, T7 frame (plain), T8 ble_scan skeleton on NimBLE (board), T9 mDNS+TCP server skeleton.
Wave 3: T10 api_server state machine (hello..subscribe adverts, ping, disconnect), T11 glue + NVS + /api + SSE, T12 raw adv end-to-end on board with python client.
Wave 4: T13 ble_gatt connect/services, T14 read/write/notify, T15 pair/cache, T16 noise, T17 entities, T18 dashboard live list.
Wave 5: T19 soak/heap/coexistence tests, T20 docs/README, T21 extraction check (component builds standalone).
Test without HA: aioesphomeapi + habluetooth/bleak_esphome in a Python venv (the same libs HA uses). Full HA only if venv tests pass but HA integration is doubtful.

## IRAM budget (T11a, measured 2026-11-30, ESP-IDF 6.1.1, ESP32, Olizig)
Linking the BT controller took IRAM to 130767 B used / **305 B free** (99.77 %). After the options below: 97231 B used / **33841 B free** (74 %).
All options are in `sdkconfig.defaults`; `rm sdkconfig && idf.py reconfigure` after changing. Measured as one batch (`idf.py size`), not per option.
| Option | Effect / cost |
|---|---|
| `ESP_WIFI_IRAM_OPT=n`, `ESP_WIFI_RX_IRAM_OPT=n` | biggest part of the ~33 KB; Wi-Fi throughput/latency a bit lower (gateway needs little) |
| `ESP_PHY_IRAM_OPT=n` | PHY calibration code in flash; slightly slower RF init |
| `FREERTOS_PLACE_FUNCTIONS_INTO_FLASH=y`, `HEAP_PLACE_FUNCTION_INTO_FLASH=y`, `RINGBUF_PLACE_FUNCTIONS_INTO_FLASH=y` | non-ISR kernel/heap/ringbuf code in flash; must not be called with the flash cache off (OTA/LittleFS writes) |
| `LOG_IN_IRAM=n`, `ESP_ROM_PRINT_IN_IRAM=n`, `LIBC_MISC_IN_IRAM=n` | logging/libc helpers in flash; no logging while flash is being written |
| `ESP_EVENT_POST_FROM_IRAM_ISR=n`, `GPTIMER/I2C_MASTER/MCPWM_ISR_HANDLER_IN_IRAM=n` | unused ISR variants; GPTIMER/I2C/MCPWM are not used here (1-Wire uses RMT, kept) |
Kept in IRAM on purpose: `UART_ISR_IN_IRAM` (UART bridge during flash writes), RMT, SPI master ISR, `ESP_TIMER_IN_IRAM`.
Further candidates if needed: `COMPILER_OPTIMIZATION_SIZE` (-Os instead of -Og), `ESP_TIMER_IN_IRAM=n`, `ESP_SYSTEM_IN_IRAM=n`.
Verified on the board after the change: ETH + Wi-Fi STA, web UI, UART bridge + radio probe, MQTT, WireGuard all up (BLE off).

### Heap finding (the real limit on this board)
Olizig runs ETH + Wi-Fi + WireGuard + MQTT + two UART bridges. Free heap (`heap_caps_get_free_size(8BIT)`, steady state, 30 s after boot):
| Build | free | min | largest |
|---|---|---|---|
| ce39138 (no BT linked) | ~59 KB (`espHeapSize 273 / Used 214`) | - | - |
| BT linked, BLE off, no release | ~13 KB (size 223 / used 210; an SSE client made `events.c` crash on a failed realloc) | 1.4 KB | 8 KB |
| BT linked, BLE off, `esp_bt_mem_release(BTDM)` at boot (glue does it) | **51-53 KB** | 37-39 KB | 45 KB |
| BLE on, default NimBLE buffers | 3.5 KB | 104 B | 1.1 KB |
| BLE on, tuned NimBLE/controller buffers (see defaults) | 1-8 KB | 100 B | 0.3-3.8 KB (httpd/MQTT stop answering, reboots) |
BLE scanning itself works (12-18 adverts/s seen, filter + batch + counters OK), but with everything else running it needs ~35-45 KB of heap that the board does not have.
Release of BT RAM is irreversible until reboot: saving the BLE page restarts the device (as designed). To run BLE on this board something else must go
(Wi-Fi driver ~36 KB, WireGuard ~20 KB, MQTT) or the other heap candidates of `HEAP_ANALYSIS.md` applied. Boards without WG/Wi-Fi are better candidates.

## API server in the firmware (T12, measured 2026-11-30, Olizig, ETH only, BLE on)
- `ble_proxy_glue.c`: one task `bleapi` (7 KB stack, 9 KB with Noise) runs `api_server_poll`; adverts go from the NimBLE callback through a 16-entry ring to the task (server is single-threaded). `api_server_t` is heap allocated: 9.2 KB (`API_SERVER_MAX_CLIENTS=2`, `API_SERVER_TX_CAP=3072`, set in the component CMake). Start of API costs ~24 KB (struct + stack); free heap 172 KB -> 148 KB at API start, 29-32 KB after full boot, min 18-22 KB with HA connected.
- Feature flags 0x61 (passive scan, raw adverts, scanner state/mode); connections: limit 0 / free 0 until the GATT backend lands.
- mDNS `_esphomelib._tcp` :6053, instance = node name (`bleName`, sanitised), TXT friendly_name/version/mac/platform/board/network (+api_encryption with a key). Only when `bleEnbl`.
- `noise_init` is renamed (`-Dnoise_init=xzg_noise_init`) because libphy exports the same symbol.
- Verified: py_test check_basic/adverts/entities PASS on the board; Home Assistant discovers (zeroconf flow `discovery_confirm`), entry loads, scanner source + 8 entities live, adverts arrive.

## Status (2026-11-30)
Done and verified: pb codec, frames, messages (golden vs aioesphomeapi), Noise (host, noiseprotocol client), API server (host + board), GATT dispatch (fake backend, bleak_esphome), entities,
NimBLE scanner, firmware glue (page `/ble`, `bleEnbl` default off), mDNS `_esphomelib._tcp`, HA auto-discovery + raw adverts (HA 192.168.168.84), IRAM budget (74% used).
GATT on the board (`gatt_nimble.c`): connect, services, read/write, notify work on two real peripherals; 20-connect loop 13 OK / 6 radio errors (133) / 1 timeout, no heap leak, no crash.
Pair/unpair/clear-cache (Just Works bonding, NVS) and scanner mode passive/active from HA are done (mode switch verified with aioesphomeapi; pairing untested on real peripherals). Open: Noise on the board, heap (about 38 KB free with BLE+API on, Wi-Fi/WG/MQTT off; BLE on needs those off),
bleak connect through HA, retry/tuning of connect failures, BLE on small heaps, move to S3/C3 for more RAM.

See also docs/SIZE_ANALYSIS.md (flash size study, -Os proposal).
