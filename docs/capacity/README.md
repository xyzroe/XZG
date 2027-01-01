# XZG capacity: measured limits

Measured with the memtest kit in [#371](https://github.com/xyzroe/XZG/issues/371) (2027-01-01/02). Earlier estimates (calculations from older measurements, not tests): [Opus 5.6](opus-5-6/README.md), [Opus 5.5](opus-5-5/README.md).

Values are internal RAM in KB, as **steady free / lowest free since boot (`espHeapMin`) / lowest largest free block**. Runs were single, with short holds (2-5 min; the target runs below 30 min) and no repeats, so the spread is unknown. Zigbee counts use synthetic device records, not real traffic.

## Boards

| Class | Board used | Flash / PSRAM |
|---|---|---|
| ESP32 without PSRAM | .87 Olizig (CC2652, Ethernet), .86 ZB-GW03 (EFR32MG21) | 4 MB / none |
| ESP32 with PSRAM | .79 T-ETH-Lite | 8 MB (4 MB used) / 8 MB |
| ESP32-S3 with PSRAM | .75 ESP32-S3 Thread BR | 8 MB / 2 MB |

## Target: radio TCP bridge + MQTT + Bluetooth on a board without PSRAM

Owner target: the radio's plain serial-to-TCP bridge, MQTT and Bluetooth (proxy **or** sensor reading) run together and stay stable. Acceptance: no reboot, no `nomem`, the web UI answers, the bridge stays connected, `espHeapMin` >= 15 KB, largest block >= 10 KB.

Board .87. Bridge traffic: a TCP client pings the radio through the bridge twice a second (every ping answered in every run). BLE proxy: the Home Assistant ESPHome client is connected. Sensor reading: 8 emulated BLE devices, all 8 seen.

| Load | Firmware | Steady free / block | `espHeapMin` | Lowest block | Result |
|---|---|---|---|---|---|
| bridge + MQTT + proxy, 30 min, no web load | 17a4ba5 (before) | 31 / 27 | 1 | 7 | fails the target (no reboot, no errors) |
| bridge + MQTT + proxy, 30 min, no web load | #386 + ble v0.5.0 (after) | 35 / 34 | **19** | **30** | **meets the target** |
| bridge + MQTT discovery + reading 8 sensors, 2 min, no web load | after | 40 / 36 | **27** | **36** | **meets the target** |
| same, plus a browser loop (1 client re-loading every page, about 14 requests/s, 1 SSE stream) | after | 31 / 28 | 2-7 | 6-8 | answers, 0 errors, no reboot; dips below the target |
| same, plus 3 clients re-loading every page at once | after | - | 1 | 9 | answers, 0 errors, no reboot; dips below the target |

What changed: the board radio lookup no longer parses the whole board table on every status publish (#386; that parse took the heap to almost 0 every 10 s with Bluetooth on), and the BLE proxy allocates the buffers of an API client only when it connects (xzg_ble_component v0.5.0, #389). Dips under heavy web load are still open (see [TODO](../TODO.md)).

## Single modules and combinations (firmware 17a4ba5)

| Load | ESP32 no PSRAM (.87) | ESP32 + PSRAM (.79) | S3 + PSRAM (.75) |
|---|---|---|---|
| Nothing on | 106 / 87 / 92 | 126 / 120 / 108 | 165 / 129 / 88 |
| Zigbee local coordinator, 24 devices | 70 / 51 / 52 | min 60 | 104 / 68 / 31 |
| Rules 16 light + 11 heavy | 89 / 54 / 68 | - | 151 / 108 / 68 |
| BLE sensor reading, no devices | 32 / 10 / 26 | 56 / 52 / 54 | 105 / 55 / 31 |
| BLE proxy, HA client | 26 / 11 / 19 (.86: min 4, fails) | 66 / 62 / 64 | 116 / 78 / 40 |
| Zigbee 24 + rules 16 + BLE 16 (+ IR 24) | fails (min 0, web errors) | 36 / 32 / 32 | 88 / 42 / 31 |
| Zigbee up to the limit with rules 16 + BLE 31 + IR 32 | fails at the start | Zigbee 64: 19 / 15 / 18; 128 fails | Zigbee 128: 53 / 38 / 31 |

## Limits

| Item | ESP32 no PSRAM | ESP32 / S3 with PSRAM | Kind |
|---|---|---|---|
| Zigbee devices (local coordinator) | 24 measured without BLE | 64 (ESP32), 128 (S3) measured with BLE 31 + rules + IR | memory; flash `persist` partition |
| BLE sensors (reading) | 12 ok, 16 fails (17a4ba5); 8 with bridge + MQTT meets the target after #386 | 32 | memory / code limit 32 |
| BLE proxy | 1 Home Assistant client (with bridge + MQTT, after #386) | as ESPHome | memory |
| IR presets | 24 | 128 (64 measured) | code limit |
| Rules file | 8 KB (16 light or 11 heavy rules measured) | 8 KB | code limit |

## Supported combinations

- **ESP32 without PSRAM**
  - Zigbee local coordinator (24 devices) + MQTT + 16 rules + IR 24: supported, about 50 KB to spare.
  - Radio TCP bridge + MQTT + Bluetooth (proxy with one HA client, or reading up to 8 sensors): supported. Keep heavy web use short.
  - Zigbee local coordinator + Bluetooth: best effort. Nothing is blocked, the web UI shows a warning, and Bluetooth stops itself when memory stays low.
- **ESP32 with PSRAM**: Zigbee 64 + rules 16 + BLE 32 + IR 24, with at least 15 KB free.
- **ESP32-S3 with PSRAM**: everything on, Zigbee 128, with at least 30 KB free.

Not measured yet: MQTT over TLS, firmware update and language download while under load, Zigbee local + BLE after #386, an S3 without PSRAM, and long soaks (leaks).
