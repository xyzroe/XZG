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
