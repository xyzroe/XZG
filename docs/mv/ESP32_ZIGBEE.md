# Zigbee coordinator on plain ESP32 (local UART)

Tested on olizig87 (<olizig87-ip>): ESP32-D0WD-V3, 4 MB flash, no PSRAM, CC2652P7 (Z-Stack 3.x.0 20260105).
Measurements and build details: see "Plain ESP32 + local UART coordinator" in https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md.

## Build and flash
Zigbee is in every variant (`esp32-4mb`, `esp32-8mb`, `esp32-16mb` and the three `esp32s3-*`). Flash layout: [PARTITIONS.md](../PARTITIONS.md).
```
. ~/esp/idf_env_x64.sh
tools/build_variant.sh esp32-4mb
tools/build_variant.sh esp32-4mb -p <port> app-flash      # app only; NVS (zbCfg/zbNet) stays
```

## UART / pins (hardware config of the board)
- zbUart 1, TX GPIO4, RX GPIO36, RST GPIO16 (zb_ctl pulse = hard reset), 115200 baud, no flow control.
- Local mode starts no 6638 TCP bridge on that UART; switching zbMode needs a restart.

## Heap (getRootData, internal RAM, no PSRAM)
- zbMode 0: ~129 KB free; local coordinator, 0 devices: ~53 KB free (zigbee ~76 KB).
- After uploading the web files and serving pages: /fs/list reported heap 48-56 KB free.
- Device table is internal heap: CONFIG_XZG_ZIGBEE_MAX_DEVICES = 64 without PSRAM.

## Back to the previous setup (S3 .80 over TCP, network 3a49) - not done automatically
Backup: ~/scratch/bak80-3a49 (README.txt, nvs_s3.bin, dev/*.json, settings/status/devices.json).
1. .87: `/api/zigbee/settings` zbMode 0 (bridge), restart; check tcp .87:6638 open (~2 min).
2. S3 .80: zbMode 1, transport tcp <olizig87-ip>:6638, restart. With S3 NVS intact the coordinator
   restores zbNet (PAN 3a49, ext 559c9befbdfe5249, ch 11) via temporary formation + NIB patch (commit cf747ab) (~2 min).
3. If S3 NVS was lost: `esptool.py -c esp32s3 write_flash 0x9000 nvs_s3.bin`, then `/fs/put` dev/*.json into
   `/fs_data/zb/dev/` (~5 min). (Procedure of 2026-12-22, before the `persist` partition. Since 2026-12-23 the records live in
   `/persist/zb/dev/`, which the file manager lists read-only.)
4. Devices of 3a49 rejoin by themselves; the S60ZBTPF socket left 3a49 and must be paired again (~1 min + button).
Total ~10 min. The new network e0ed on .87 is lost by this (its zbNet stays only in .87 NVS).

## Hardware check 2026-12-13 (.87, network e0ed ch15, 1 device S60ZBTPF)
- MQTT (broker HA .84, user xzg, topic XZG-87): `XZG-87/zigbee/status` up, `<ieee>/state` JSON (status/power/voltage/current/energy/LQI), `<ieee>/avail` online.
- HA discovery: 16 retained configs for the socket (switch status, sensors energy/voltage/current/power, protections, powerOnStatus select, thresholds), avty = XZG-87/status + device avail.
- `XZG-87/zigbee/<ieee>/set/status` on/off: state on -> power 11 W, current 0.07 A; off -> 0 W. Works.
- Availability: the socket reports every few s, so the 300 s ping (ZB_AVAIL_PING_MS) never fires; mains timeout 600 s; avail stays online.
- Reboot (`/api?action=8&cmd=3`) and two MQTT-save restarts: network e0ed and the socket come back without pairing, devdb intact.
- Web /zigbee (MQTT off): table with coordinator row + socket, Map (screens/zigbee-esp32-uart.png), device tabs Data/Attributes/Binds/Reporting/Clusters/Options present.

## Heap is the limit on ESP32 without PSRAM (measured via getRootData, 1 s samples)
- MQTT off: 22-26 KB free after boot; MQTT on + HA discovery: 12-14 KB; after a map scan + binds/reporting reads: 7 KB (stable, diag cache stays in RAM).
- With MQTT on (12-14 KB) the file handler sends 200 + 0 bytes for dash.js/zigbee.js: /zigbee page is blank.
- With 17-19 KB (fragmented) `GET /api/zigbee/device?ieee=` (3.7 KB JSON) and `/api/zigbee/diag` fail with 500 (cJSON print); right after boot they work.
- (Before the fix below.) Estimate: MAX_DEVICES 64 is not realistic here; the table itself is preallocated, but per-device JSON (props, state, options) and web/MQTT buffers do not fit. Usable: a few devices with MQTT, web only with MQTT off. ESP32 without PSRAM = demo only; for real use S3/PSRAM (or stream JSON in chunks, free the diag cache, smaller httpd scratch).

## Fix 2026-12-13: library buffer (cause of the low heap above)
Cause: `zb_lib` task allocated its 64.5 KB work buffer (`ZB_LIB_MAX_INDEX` + 512) at start and held it forever.
With PSRAM it sat in PSRAM; without PSRAM it took 64 KB of internal heap. Now the buffer is allocated only while an
index refresh (64.5 KB) or a description fetch (32.5 KB, `ZB_LIB_MAX_DESC` + 512) runs and is freed right after;
if the allocation fails the job backs off (`ESP_ERR_NO_MEM`), index retry in 300 s.
`GET /api?action=1&param=root` now also returns `espHeapMin` (lowest since boot, KB) and `espHeapBlock` (largest free block, KB).

| .87, MQTT + HA/HOMEd discovery on, 1 device | before | after |
|---|---|---|
| free heap idle | 12-14 KB | 82 KB |
| free heap minimum under load (pages + map scan + binds/reporting) | 7 KB | 63 KB (32 min soak, load every 5 min) |
| largest free block | n/a (JSON prints failed) | 60 KB (min), 68 KB idle |
| /zigbee page, dash.js/zigbee.js | 200 + 0 bytes (blank page) | full size, page works |
| /api/zigbee/device, /diag | 500 | 200 |

Services on .87 during the test: BLE proxy off (its BT controller RAM is released at boot when off, see
`bt_proxy_glue_start`), netlog off, WireGuard off, WiFi STA off, 6638 bridge off (local mode). Nothing else had to be disabled.

Since component v0.5.0 (binary device descriptions, 2026-12-22) most of the numbers above are history. Measured on olizig87 with the 4 MB Zigbee image,
MQTT off, every synthetic device another model: 12 devices 98 KB free (29 KB with v0.4.3), 24 devices 79 KB, 31 devices 66 KB; every
model of the library loads, also the 20-button FreePad. With 31 devices the 704 KB file system was full before the RAM. Details:
https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/memory.md

Recommendations for ESP32 without PSRAM:
- Keep BLE proxy off (BT controller RAM ~40-100 KB) and WireGuard off; MQTT without TLS (TLS buffers 16+4 KB).
- The description library is always the project's `ddb` branch (through the GitHub mirror of the General page when set, see [GITHUB_MIRROR.md](../GITHUB_MIRROR.md)); new devices get no description while it is unreachable. The Zigbee page warns after two failed attempts.
- maxDevices 64 stays the default; per-device RAM is a few KB of JSON, so ~20-30 real devices are realistic.
- Not changed (not needed after the fix): diag cache (cJSON), JSON printing of /device|/diag|/map, httpd/file buffers, zigbee task stacks.
