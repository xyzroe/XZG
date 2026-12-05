# Migration from legacy XZG (bridge)

The migration bridge (`tools/bridge`) is the only component that knows the legacy Arduino settings. The main
firmware has **no migration code**; it just reads `storage/*` like on a fresh install.

## Order of events (real run)
1. **Import** (once): the legacy namespaces `network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`
   (default NVS partition, read only) are mapped to the IDF JSON blobs in namespace `storage` (same keys). Each blob is
   written and read back. A blob is written only when at least one legacy key of its namespace was really read;
   a namespace without readable keys never overwrites an existing `storage/*` blob with defaults.
   The bridge cannot read `boards.json`, so the hardware status is stored as `HW_MANUAL` (3); the UI asks to confirm.
2. **Point of no return**: marker `storage/migrated` (u32 time) is written (not in a dry run). A run cancelled during
   the countdown leaves no marker, so the next run imports again from the (possibly edited) legacy settings.
3. **Stage + verify** the new image (legacy app slot / LittleFS are destroyed from here on).
4. **ERASE_LEGACY**: right before `fw_finish` the five legacy namespaces are erased, but only those that exist
   (probed read-only first; no empty namespace is created). `storage` is never touched except for the marker.
5. **Finisher** resets the chip into the new firmware.

## Guards
- **Import guard**: if `storage/migrated` exists the import is skipped (`import skipped (already migrated)`). The legacy
  namespaces may already be erased, and importing again would overwrite good `storage/*` blobs with defaults. The
  network bring-up then uses `storage/network-config` and `storage/hw-config`.
- **Idempotent erase**: after a reset in the finisher window the resumed bridge erases again (nothing left = no-op).
  A failed erase is logged (`ERASE_LEGACY failed`) and the migration continues; leftovers are harmless.
- **Dry run** (`CONFIG_BRIDGE_DRY_RUN`): no marker, no erase, no flash writes.

## Tests
Host tests (fake kv ops): erase touches only existing namespaces and never `storage`, marker guard, no blob from
namespaces without readable keys. Run `CJSON_DIR=<.../espressif__cjson/cJSON> sh tools/bridge/test/run.sh`.

## Hardware verification (Olizig, legacy 20240914, 4 MB ESP32, UART + RTS "power cut")

Harness: `test/hw/hw.py` (restores a full flash backup with esptool, uploads the bridge through the legacy `/update`,
points it at a LAN manifest server `test/serve.py`, optionally resets the board a given time after a log line).
`test/hw/matrix_resume.sh` and `test/hw/matrix_finisher_windows.sh` run the scenarios below. Reset = EN pulled low through
RTS, which stops the chip like a power loss (flash writes in flight are cut the same way).

| Scenario | Result |
|---|---|
| Bridge in app0 (legacy updated once before), full run | migrated, new firmware up |
| Bridge in app1, full run (self-copy to app0, resume, stage, erase legacy NVS, finisher) | migrated, legacy NVS keys gone, `storage` has the 5 blobs |
| Reset in the middle of the self-copy | bridge boots again from app1, repeats the copy, migrated |
| Reset in the middle of the image download | bridge resumes (no re-import, no countdown), migrated |
| Reset right after the legacy NVS erase | bridge resumes, migrated |
| Finisher reset at +0.00 .. +0.08 s (partition table write) | NO BOOT: bootloader loops (no partition table). USB needed |
| Finisher reset at +0.08 .. +0.45 s (bootloader write) | NO BOOT: ROM reports `invalid header 0xffffffff`. USB needed |
| Finisher reset at +0.55 s (end of bootloader / otadata write) | NO BOOT: RTCWDT reset loop. USB needed |
| Finisher reset at +0.70 s and later | the finisher had already finished: migrated |

The whole finisher (table, bootloader, otadata) takes about 0.6 s; that is the only unrecoverable window, nothing before
it loses data or cannot be resumed. Recovery for a board that fell into it: USB flash of the old firmware image or of the
new full image (settings in NVS at 0x9000 are not touched by the finisher, so a USB flash without erasing NVS keeps them).
