# Heap (RAM) optimisation: all stages

Free internal heap on ESP32. Stages were measured on different boards, images and settings, so compare
"before" and "after" inside one row, not between rows.

| # | Date | Stage | Board, state | Before | After |
|---|------|-------|--------------|--------|-------|
| 1 | 2026-11-30 | First pass (`fd8af83`) | UZG-01, Ethernet only, idle | 96.6 KB | 168 KB |
| 2 | 2026-12-13 | Zigbee library buffer | no PSRAM, local coordinator, MQTT + HA, 1 device, idle | 12-14 KB | 82 KB |
| 2 | 2026-12-13 | same | lowest under load | 7 KB | 63 KB |
| 3 | 2026-12-22 | Binary device descriptions (component v0.5.0) | 4 MB Zigbee image, MQTT off, 12 devices | 29 KB | 98 KB |
| 4 | 2026-12-22 | Streamed HOMEd discovery (component v0.5.2) | MQTT + HA + HOMEd, 3 large devices, lowest | 11-20 KB | 59 KB |
| 5 | 2026-12-22 | Second pass over the firmware | ESP32 + PSRAM, Zigbee, idle / after Wi-Fi scan | 137 / 102 KB | 151 / 150 KB |
| 5 | 2026-12-22 | same | ESP32-S3, Zigbee + BLE + MQTT | 133 / 65 KB | 148 / 147 KB |
| 5 | 2026-12-22 | same | no PSRAM, standard image | 150 / 112 KB | 155 / 153 KB |
| 5 | 2026-12-22 | same | no PSRAM, Zigbee image | 106 / 67 KB | 111 / 111 KB |
| 6 | 2026-12-23 | Device limit decided at start (component v0.5.6) | no PSRAM, 24 saved devices | out of memory, reboot | lowest 63-83 KB |
| 7 | 2026-12-28 | Bluetooth, stacks, Zigbee tasks (BLE v0.3.0, Zigbee v0.7.6) | PSRAM, page load: off / proxy / sensors | 116 / 32 / 40 KB | 132 / 69 / 66 KB |
| 7 | 2026-12-28 | same | PSRAM switched off | 103 / 15 / 24 KB | 118 / 33 / 42 KB |
| 8 | 2026-12-28 | IR task and receive buffers on demand (IR v0.3.1) | PSRAM, both IR pins set, not listening: free / lowest | 131 / 103 KB | 139 / 113 KB |

Stage 5 numbers are in bytes / 1000.

## How each stage was done

1. Web server stack 32 -> 10 KB, Wi-Fi driver loaded only when needed, 4 KB file buffer per request instead of 8 KB
   held for ever, `events` task stack 6 -> 4 KB.
2. A 64.5 KB library work buffer was held all the time; now it is allocated only for an index refresh or a
   description fetch and freed right after.
3. The component stores device descriptions in a compact binary form instead of JSON trees.
4. Large HOMEd definitions are sent to MQTT as a stream (`main/mqtt_stream.c`), not built in RAM first.
5. Wi-Fi driver unloaded after a scan and the fallback AP, one WireGuard peer without a polling task, `radio_info`
   task only while it works, smaller web server and Ethernet stacks, MT bridge on :8765 can be switched off.
   PSRAM, when present, takes cJSON, TLS and `malloc()` above 512 bytes.
6. Records above the limit stay on the flash (about 7-8 KB of RAM per device):
   [STORAGE_AND_UPDATES.md](../STORAGE_AND_UPDATES.md), section 8.
7. NimBLE pools and the buffers of the proxy through `malloc()` (PSRAM when present), fewer NimBLE blocks, `events`, `mqtt_pub`, `mdns`
   stacks 4 -> 3 KB, `timesync` 3 -> 2 KB, Ethernet send buffers 10 -> 6, task of the Zigbee library only while it works, memory only for the
   Zigbee adapter in use.
8. The IR task runs only for a request, a send or while the receiver listens; the receive buffers exist only while it listens or learns.
   Without IR pins there was no task before either.

## Not applied

| Item | Proposal | Saving | Risk |
|------|----------|--------|------|
| Ethernet receive buffers | 10 -> 6 | 2 KB | measured: uploads 105 -> 48-88 KB/s |
| Stack of the NimBLE host | 4 -> 3 KB | 1 KB | measured: only 588 B left with two connections |
| `BT_NIMBLE_LOW_SPEED_MODE` on the ESP32-S3 | code to flash | 252 B | not worth it |
| Wi-Fi RX buffers with STA on | 10 -> 6 | ~6 KB | low |

## How to measure

- `espHeapSize` / `espHeapUsed` / `espHeapMin` / `espHeapBlock` in `GET /api?action=1&param=root`; compare builds by
  free internal bytes (`heap` in `GET /fs/list`).
- Per task and per step: build with `CONFIG_XZG_HEAPDIAG=y`, then `GET /api?action=1&param=heapDiag`.
- Check stack peaks (`uxTaskGetStackHighWaterMark`) before shrinking a stack.
- Component details: <https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/memory.md>
