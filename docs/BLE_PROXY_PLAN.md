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
