# Migration from legacy XZG (bridge)

Overview for users and testers (flow, settings mapping, limits, security, release checklist): [docs/MIGRATION_FROM_LEGACY_XZG.md](../../docs/MIGRATION_FROM_LEGACY_XZG.md).
This file is the import layer detail plus the log of the first bridge generation.

The migration bridge (`tools/bridge`) is the only component that knows the legacy Arduino settings. The main
firmware has **no migration code**; it just reads `storage/*` like on a fresh install.

## Order of events
1. **Import**, on every start before the point of no return: the legacy namespaces `network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`
   (default NVS partition, read only) are mapped to the IDF JSON blobs in namespace `storage` (same keys). Each blob is
   written and read back. A blob is written only when at least one legacy key of its namespace was really read;
   a namespace without readable keys never overwrites an existing `storage/*` blob with defaults.
   `boards.json` is embedded in the bridge (`legacy_boards.c`, `legacy_hw_resolve`): a board name known to it -> status `HW_USER` (4),
   vendor/logo/css copied. The legacy firmware invents `Multi_<n>` when several boards share the same pins; such a name is
   unknown, so every board with identical eth/uart1/misc pins becomes a candidate (`storage/hw-cand`): one -> `HW_AUTO` (1),
   several -> `HW_CONFIRM` (2) with the first one applied (the UI shows the same pick list as after autodetect); none -> `HW_MANUAL` (3).
   Other mapping rules: `tempOffset` is imported with the opposite sign (legacy shows `raw - offset`, the new firmware `raw + offset`);
   UART1 `role` is Z-Stack (1).
2. **Point of no return**: marker `storage/migrated` (u32) is written and read back. Without it nothing destructive starts. A run
   cancelled in the countdown leaves no marker, the next one imports again from the (possibly edited) old settings.
3. Loader, certs and blank areas are written and verified (README, steps 6-8).
4. **ERASE_LEGACY**: the five old namespaces are erased, only those that exist. `storage` is not touched. This also makes room for the
   loader command (NVS `ldr`), which is written next.
5. Finisher, then the loader installs the app; both find the settings in `storage`.

## Guards
- After the point of no return (marker and journal) the import is skipped: the old namespaces may be gone. The network comes up with
  `storage/network-config` and `storage/hw-config`.
- The erase can be repeated (nothing left = no-op). A failure is logged, leftovers are harmless.
- Dry run (`CONFIG_BRIDGE_DRY_RUN`): no marker, no erase.
- Single-core chip (ESP32-SOLO-1, ESP32-S0WD): only a release with `esp32-4mb-solo` and a single-core loader (`loaders.esp32.cores` = 1) fits, a
  dual-core build stops at the start there. `fw_dual_core()` reads the eFuse (`esp_chip_info`), which is right in the single-core build of the
  bridge too. Before the point of no return the bridge first looks for such a release (`solo_gate()`): until it is found the settings are only
  read (for the network) and every writing function of `bridge_core.c` fails. None found: the page says why, and *Back to the old firmware* or
  5 minutes start the old firmware again. Behind the point of no return the only way is forward: it waits for a release that fits. `ready()` and
  `fw_finish()` check the record in the loader image (`main/xzg_cores.h`), so a loader that would not start never gets the board.

## Tests
Host tests (fake kv ops): erase touches only existing namespaces and never `storage`, no blob from
namespaces without readable keys. Run `CJSON_DIR=<.../espressif__cjson/cJSON> sh tools/bridge/test/run.sh`.

# First generation of the bridge (two app slots, 2026-12)
Everything below was measured with the old bridge, which installed the app itself. Import and self-copy are unchanged; flash plan,
finisher order and recovery are new, see README.md. The recovery mode described here no longer exists: the loader does that job.

## Hardware verification (Olizig, legacy 20240914, 4 MB ESP32, UART + RTS "power cut")

Reset = EN pulled low through RTS, which stops the chip like a power loss (flash writes in flight are cut the same way).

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

| Corrupted image on the server (one byte flipped, manifest keeps the good SHA-256) | bridge refuses three times (`SHA-256 mismatch`), stays on its status page, nothing destructive was done |
| HTTPS to github.com (TLS chain, redirect to the CDN) | works after the main task stack was raised to 10 KB (the 3.5 KB default overflowed on the first TLS handshake) |
| New firmware resets 3x right after start (simulated crash loop, reset 5 s after boot) | bridge retries twice, on the third start it stays in recovery mode (EN/RU page); "Download and reinstall main firmware" restores the app in about 40 s without touching table/bootloader/NVS |

| **Current legacy 20261115 on a second board (UZG-01, Multi_12 autodetected), real settings changed through the legacy web API** (MQTT on <host-ip>:1884, user/pass, topic, intervals; time zone Europe/Kyiv; NTP servers; hostname) | migrated in ~130 s, bridge started from app1: MQTT block identical (enable/server/port/user/pass/topic/update/reconnect), time zone and NTP carried over (NTP now in `network-config`), hw-config kept as board `Multi_12` status 3 with the legacy eth pins and uart1 pins, `baud` 12 (= 115200 / 9600); `vpn-config` correctly absent (nothing was set); legacy keys erased; hostname is not carried over (new firmware derives `deviceId` from the MAC) |
The whole finisher (table, bootloader, otadata) takes about 0.6 s; that is the only unrecoverable window, nothing before
it loses data or cannot be resumed. Recovery for a board that fell into it: USB flash of the old firmware image or of the
new full image (settings in NVS at 0x9000 are not touched by the finisher, so a USB flash without erasing NVS keeps them).

## After migration: rollback and recovery

The new bootloader has app rollback enabled. If the new firmware in app1 (0x1A0000) resets before it marked itself valid
(first ~30 s), the bootloader falls back to app0, which still holds the bridge, now running on the TARGET table
(hardware log `test/hw` / `/tmp/bridge/hw/t3_rollback.log`). Before WP3g the bridge failed its precheck there and re-selected
app1 as VALID, so a firmware that crashed on every start looped forever.

Now (`main/recovery.c`, pure `br_rec_decide`, host test `test/test_recovery.c`), right after the finisher-resume check:

- Not post-rollback (legacy table, running slot not app0, or journal SAFE_SET..BOOTLOADER = interrupted finisher): normal flow.
- NVS `bridge/bounce` (u8) < 2: increment it, otadata -> app1 with state NEW (not VALID, so the bootloader keeps its rollback
  accounting), log `rollback detected, trying the main firmware again (n/2)`, restart.
- bounce >= 2: RECOVERY mode. Network from the `storage` blobs (as when the import is skipped), status page (EN/RU) "main
  firmware failed to start twice; recovery mode" with two buttons:
  - **Download and reinstall main firmware** (`POST /reinstall`): manifest -> size probe -> otadata -> app0 (bridge) VALID ->
    stream the app image ONLY into app1 (per-sector erase/write/read-back, SHA-256 + size + header vs manifest). No table,
    bootloader or legacy work. Then bounce = 0, otadata -> app1 NEW, restart.
  - **Try main firmware again** (`POST /retry`): bounce = 0, otadata -> app1 NEW, restart.
  - `/?manifest=<url>` override is accepted in this mode (tests); the bridge restarts into recovery mode again.
- Resumability: until the image is written and verified, otadata points to app0, so a power loss mid-write returns to
  recovery mode; the reinstall simply runs again (idempotent).
- Dry run: no NVS counter write, no otadata change, no flash write (download is verified only); it goes straight to the page.
- Known limit: the counter is only reset by the bridge (buttons). A main firmware that later rolls back again starts at the
  stored value; the main firmware may erase `bridge/bounce` after it marked itself valid.

### Not covered by the hardware tests

- A full run against a real GitHub release (no release with a `manifest.json` for this repo exists yet; the TLS/redirect path
  was exercised against an existing legacy release URL and the plain-http LAN manifest server).
- Ethernet-less / Wi-Fi-only boards, and boards other than the Olizig (the imported pins come from `/configHw.json` or NVS `hw-config`).
- A legacy device that had `autoIns` or Wi-Fi-only settings; the Olizig test unit had default network, no MQTT.
- Flash with a different size than 4 MB, secure boot / flash encryption (the bridge checks the chip and table and refuses otherwise).
- A real ESP32-SOLO-1. Until 20261225 the bridge refused every single-core chip; since then it migrates it to `esp32-4mb-solo` (see "Guards").

### Round 2 (bridge 1ecdef8: Multi_N candidates, tempOffset sign, role Z-Stack), short runs on both boards, legacy 20240914 and 20261115
| Board | Result |
|---|---|
| Olizig (.87) | both migrated; MQTT/time zone/NTP/socket port carried over; board `Olizig` status 4, no candidates; role 1; temperature legacy vs new within 0.1 C (offset -20 / -19) |
| UZG-01 (.88) | both migrated; settings identical; board `UZG-01` status 2 with candidates UZG-01, CZC-1.0, HG POE Plus, WGNETZG (no `Multi_*` left); role 1; temperature 29.6 vs 28.4 C (20240914) and 28.6 vs 34.1 C (20261115, single readings, sensor noise); TCP socket closed because legacy `workMode`=USB is carried over (by design) |
Not carried over (as designed): hostname, refreshLogs.


Raw results of the 2026-12-06 runs: `test/hw/results/2026-12-06/` (the scripts named there were replaced by `test/hw/hw.py`).
