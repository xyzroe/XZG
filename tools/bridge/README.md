# XZG migration bridge

Standalone ESP-IDF project (not part of the normal firmware build). Purpose: OTA migration of legacy XZG (Arduino) devices to
XZG_esp-idf. Only legacy **layout A** is targeted (nvs 0x9000/0x5000, app0 0x10000/0x140000, app1 0x150000/0x140000,
spiffs 0x290000/0x160000). The bridge must fit an A slot (hard limit 0x140000; plan limit FP_BRIDGE_MAX = 0x100000, CI size gate in CMake/`size_gate.cmake`); `partitions_legacyA.csv`
is used for that size gate only.

## What exists (WP1)
- `main/legacy_import.{c,h}`: pure mapping layer. `legacy_import_to_json(ops, out)` reads the legacy Preferences namespaces
  (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`) through `struct legacy_kv_ops` and builds the IDF JSON
  blobs (same keys as `main/config.c` / `main/board.c`; absent keys get the IDF defaults). Secrets are never logged:
  `legacy_import_print_masked()` replaces them with `***`. `legacy_erase_legacy_namespaces()` is called by the bridge once, right before the finisher; `legacy_import_allowed()` is the marker guard (see `MIGRATION.md`).
- `main/bridge_main.c`: inits NVS, dry-run import, prints the masked JSON, idles. No network, no writes.
- Mapping notes: IANA `timeZone` is copied as is (IDF `timesync.c` converts); ntpServ1/2 move to network-config; dropped: hostname,
  refreshLogs, upd*/autoIns, zbRole/zbFw, wifiPwr/wifiMode/IPv6, hn*; web login/password is mapped 1:1 (harmless, not required).
  hw-config: board name, eth pins/phy/clk, uart1 pins, baud = serialSpeed/9600, tcpPort = socketPort, role Z-Stack (1), misc pins; `tempOffset` sign inverted; unknown board names (legacy `Multi_N`) resolved to candidates from the embedded boards.json.
  status 4 if `board_known` callback says the name is in boards.json, else 3 (UI asks to confirm). Legacy phyType index ->
  IDF name (Arduino enum order: LAN8720, TLK110, RTL8201, DP83848, DM9051, KSZ8041, KSZ8081) is **unverified** (no Arduino headers here).

## Settings migration
See [MIGRATION.md](MIGRATION.md): import guard (`storage/migrated`), one-shot erase of the legacy namespaces before the finisher.

## Build
    . ~/esp/idf_env_x64.sh
    cd tools/bridge && idf.py build      # cJSON comes from the espressif/cjson managed component

## Host test (no ESP headers)
    tools/bridge/test/run.sh              # uses ../managed_components after one build, or CJSON_DIR=<.../espressif__cjson/cJSON>

## Flash plan + writer (WP2)
- `main/flash_plan.{c,h}` (pure, host-tested): plan for running slot 0x10000/0x150000, dest = target app1 0x1A0000 (max 0x190000),
  table classifier (legacy A / target / unknown, entry-by-entry + 0xEBEB MD5 row), journal records, otadata entry builder, resume.
- `main/flash_writer.{c,h}` (ESP only): `fw_precheck` (4 MB, running slot, table A + MD5), `fw_stage` (stream -> per-sector
  erase/write/read-back, PSA SHA-256, CRC32 of the read-back), `fw_otadata_select`, `fw_table_write`/`fw_bootloader_write`
  (standalone, 3 retries, restore old on failure), `fw_finish` -> IRAM `finisher()`.
- **Scratch** = 0x330000..0x3E0000 (target littlefs, 0xB0000): never overlaps dest (0x1A0000..0x330000) nor the journal.
  Only the part of the final image overlapping the *running bridge* is staged; the bridge extent is its image size rounded to
  4 KB (limit 0x100000 -> max staged 0xB0000 = scratch size exactly: S-0x50000 <= 0xB0000). Bridge in app0: no overlap, nothing staged, but staging overwrites legacy app1.
  Bridge in app1 (0x150000): since WP3e it first **copies itself to app0** (see "Self-copy" below) and then follows the
  app0 plan, so nothing is staged via scratch for either slot (the scratch path stays in the code but is unused). Reason
  (S2 hardware run): a reset inside the finisher with the bridge in app1 left neither a resumable bridge (dest 0x1A0000..
  overwrites it) nor a working legacy app0 (damaged LittleFS, board-detect reset loop) -> USB only.
  The main firmware must (re)format littlefs on first boot (scratch content is garbage for it).
- **Journal**: sector 0x3F0000 (legacy coredump; inside target coredump, which the main fw erases when needed). Append-only 32-byte
  records (magic, state, seq, slot, image size, staged CRC, CRC32); last valid wins; torn records skipped. States:
  NONE, PRECHECKED, SELFCOPYING, SELFCOPIED (app1 only), STAGING, STAGED, SAFE_SET, COPIED, TABLE, BOOTLOADER, DONE. Flash truth (table kind, bootloader bytes,
  staged CRC) overrides the journal in `fp_resume`; unknown table -> nothing is ever written.

### Self-copy (bridge in legacy app1, WP3e)
After the countdown (point of no return) and before staging: journal SELFCOPYING -> `fw_selfcopy_to_app0()` (bridge
extent = image size rounded to 4 KB, per-sector erase/write/read-back via esp_flash, caches on, then SHA-256 of 0x150000..
vs 0x10000.. compared) -> journal SELFCOPIED -> otadata -> app0 -> restart. The copy in app0 boots, sees SELFCOPIED (or a
later state) and resumes **without countdown** (legacy app0 is gone): import, network, manifest, then staging and the
finisher exactly as for an app0 bridge (staged 0 B, dest never overlaps app0, finisher resumable via the journal).
Limits: app0 + extent must stay below dest (0x1A0000) and within the legacy slot (0x140000); FP_BRIDGE_MAX 0x100000 is
kept as product limit (current bridge 0xE5CA0 dry / 0xE6050 real). Status page: "copying bridge to app0, do not power off".

### Finisher order: copy -> table -> bootloader -> otadata
The finisher runs `spi_flash_disable_interrupts_caches_and_other_cpu()` (IRAM, cache_utils.c:122) and then only ROM/IRAM code:
`esp_rom_spiflash_erase_sector/write/read` (esp_rom/patches/esp_rom_spiflash.c, placed `noflash` by esp_rom/linker.lf),
`esp_rom_crc32_le` (ROM 0x4005cfec), `esp_rom_software_reset_system` (= ROM `software_reset`, esp32.rom.api.ld:46). All data is
`DRAM_ATTR` and prepared beforehand (new/old table, new/old bootloader, otadata entries, journal records). No logging inside.
`esp_flash_write/erase_region` are IRAM too (esp_flash_api.c:780/1235) but `esp_flash_read` is not, so ROM calls are used throughout.
Order reasoning: the table goes **before** the bootloader. The old (Arduino IDF 4.4) bootloader reads the new table fine (same
format), and the new 6.1.1 bootloader reads the old table fine; so either intermediate state boots. Table first keeps the old,
proven bootloader during the table window; the bootloader window comes after a verified table, and the otadata switch is
LAST so nothing selects the final image before the table that describes it exists. Old table/bootloader are kept in RAM and
written back if 3 retries fail.

### Power-loss table (what boots if power is lost during the step)
| step | bridge in app0 | bridge in app1 |
|---|---|---|
| precheck | bridge (countdown again, legacy intact) | bridge (legacy intact) |
| self-copy (SELFCOPYING) | n/a | bridge in app1 (otadata unchanged); app0 half-written -> copy redone at once, no countdown |
| SELFCOPIED, before otadata switch | n/a | bridge in app1: SHA equal -> only otadata switch + restart, else copy redone |
| after otadata -> app0 | n/a | bridge copy in app0: resumes, no countdown |
| staging, staged | bridge (re-stage, no countdown) | bridge in app0 (same as left column) |
| set safe target, finisher copy (no-op) | bridge | bridge in app0 |
| **table write (~50 ms)** | **brick, USB** | **brick, USB** |
| after table | bridge (= new app0 0x10000), resumes at TABLE/BOOTLOADER | same (bridge copy is in app0) |
| **bootloader write (~150 ms)** | **brick, USB** | **brick, USB** |
| otadata (DONE) | either entry: final image (state NEW) or previous selection | same |
| final image fails first boot | new 6.1.1 rollback bootloader returns to the previous otadata entry | same |

### Watchdogs and duration of the finisher (WP3d, first hardware run)
First real run (bridge in app1, overlap 0x96000 B) reset with `rst:0x8 (TG1WDT_SYS_RESET)` right after
"caches off now", then the device boot-looped (legacy app0 partly overwritten). Causes and fixes:
- Interrupt WDT (TG1 MWDT, 300 ms) is fed from the tick ISR, impossible with interrupts off; task WDT (TG0) and the
  RTC WDT (armed by the bootloader, `CONFIG_BOOTLOADER_WDT_TIME_MS` = 9 s) are not fed either.
- Fix: `finisher_run()` (IRAM) disables caches, then **disables TG0, TG1 and RTC WDT** via `wdt_hal_*`
  (`wdt_hal_iram.o`, `noflash` in `esp_hal_wdt/linker.lf`, verified at 0x4008xxxx with nm/objdump; contexts are DRAM
  data, no `wdt_hal_init`). Disable instead of feed-only, because a single ROM sector erase may exceed 300 ms.
  The overlap copy still feeds all three every 16 sectors (64 KB) and after each phase, as a safety net.
  Success: never re-enabled (ROM software reset). Failure (returns to the bridge): TG0/TG1 re-enabled if they were on;
  RTC WDT stays off (the bridge never fed it).
- Also fixed: the cache-off window ran partly in flash code (`fw_finish` after `spi_flash_disable_...`); everything
  between cache disable and enable is now one IRAM function.
- Duration estimate per 4 KB sector: erase 45 ms typ / 400 ms max, program 16 pages x 0.7 ms typ / 3 ms max, read-back
  and CRC < 1 ms. 0x96000 B = 150 sectors: **~9 s typical, ~70 s worst case**; table + bootloader + otadata add < 2 s.
  Unmeasured on hardware (add a timestamp to the next UART log).

### Reset inside the finisher
- **Bridge in app0** (bridge intact): the journal still says SAFE_SET/COPIED/TABLE/BOOTLOADER, the bridge boots,
  `try_resume()` classifies the flash and calls `fw_finish` from that state, i.e. it retries automatically.
- **Bridge in app1**: obsolete since WP3e: the bridge self-copies to app0 before staging, so the finisher always runs
  from app0 and resumes like the case above. Only the table (~50 ms) and bootloader (~150 ms) windows remain brick windows.

## Status / not done
Not covered: flashing on a real legacy device (everything is unverified on hardware), CI size gate, the image size limit (see WP3b). size gate.

## WP3a: legacy hardware config (LittleFS) and real-device fixture
- Legacy 20240914 devices have **no `hw-config` NVS namespace**; the board lives only in LittleFS `/configHw.json`
  (flat keys = the old hw-config NVS keys: `board`, `addr`, `pwrPin`, `mdcPin`, `mdiPin`, `phyType`, `clkMode`, `zb*Pin`, `btn*`, `led*`, `uartSel*`).
- `legacy_hw_from_json(json, base_ops)` (legacy_import.c): same mapping/status rules as the NVS path; `base_ops` supplies
  system-config values (serialSpeed/socketPort/tempOffset) and `board_known`; NULL -> defaults. Empty board / bad JSON -> NULL (IDF autodetect).
- `main/legacy_lfs.{c,h}`: `legacy_lfs_read_hw(out, max)` mounts partition label `spiffs` (subtype 0x82) **read-only**
  (`joltwallet/littlefs`, `read_only=true`, `format_if_mount_failed=false`), reads `/configHw.json`, unmounts. `bridge_main.c` uses it
  when NVS has no hw-config. Bridge size 0x298C0 (limit 0x100000).
- Fixtures `test/fixtures/` (Olizig test device, legacy 20240914; secrets already `***`): `olizig87_nvs.json` (app namespaces only),
  `olizig87_configHw.json`. `test/test_fixture.c` runs them through the importer (run via `test/run.sh`). Finding: this device has only
  `system-config` and `vpn-config` in NVS (no network-config/mqtt-config/hw-config); the network blob is still produced from system-config keys.
- Extracting fixtures from a dump: NVS = small python page parser (nvs_tool.py needs py>=3.10); LittleFS = `littlefs-python`
  (`LittleFS(block_size=4096, block_count=size/4096)`, load image into `fs.context.buffer`, mount) in a venv outside the repo.
  Legacy LittleFS: block 4096, volume label /lfs2 (Arduino), littlefs v2.

## WP3b: orchestration (network, HTTPS download, staging, countdown, dry run)

    legacy web "update" -> bridge in the other legacy slot -> reboot
    BOOT      fw_precheck (table A, 4 MB) -> otadata = bridge slot (power loss reboots the bridge) -> journal PRECHECKED
    IMPORT    legacy NVS (+ LittleFS /configHw.json, read-only) -> NVS "storage" blobs network-/system-/mqtt-/vpn-/hw-config,
              each read back; legacy namespaces stay intact (the main fw erases them later)
    NET       ETH (hw-config eth{}: LAN8720 driver, other PHYs generic; clk 0_IN/0_OUT/16_OUT/17_OUT) and/or Wi-Fi STA,
              DHCP or static as imported; open AP XZG-BRIDGE-XXXX (192.168.4.1) after 60 s without IP; SNTP; status page on :80
    CHECK     manifest (schema 1, esp32, app size <= 0x190000, sha256) -> plan -> size probe of the app URL (status 200, Content-Length
              == manifest size; no body, NO flash writes). 3 tries, 30 s apart, then FAILED (legacy boots, nothing changed)
    COUNTDOWN marker storage/migrated=<unix ts>; big RU/EN warning (page + UART); 30 s (CONFIG_BRIDGE_COUNTDOWN_S);
              Cancel is possible until the countdown ends: legacy firmware still fully intact -> boot back to it
    STAGE     POINT OF NO RETURN ("do not power off"; cancel ignored): journal STAGING, app streamed through fw_stage per plan
              (header checks 0xE9, chip esp32, app desc 0xABCD5432, project_name; SHA-256 + size vs manifest; journal STAGED).
              Dry run: download + verify only, nothing written. 3 tries, then FAILED
    FINISH    otadata -> legacy app0 if it survives, journal SAFE_SET, fw_finish (IRAM; table + bootloader from payload/) -> reset
    terminal  FAILED / CANCELLED / DRY_DONE: legacy intact -> otadata = legacy slot + reboot; else stay in the bridge (reset retries)

Pure logic in `main/manifest.c` (parse, app URL, URL policy, header check) and `main/bridge_sm.c` (transitions); host test
`test/test_manifest.c` (in `test/run.sh`). ESP files: `net.c`, `fetch.c` (esp_http_client, manual redirect loop, https only
unless override), `web.c` (GET /, POST /cancel, GET /?manifest=), `bridge_main.c`. Resume: a journal state SAFE_SET..BOOTLOADER
at boot re-enters `fw_finish` via `fp_resume` (real mode only; `reserved[0]` of the journal record stores the bridge size).

**Cancel limits** (staging used to run before the countdown and could destroy the legacy firmware, now it runs after it):

| State | Cancel | What happens |
|---|---|---|
| BOOT, IMPORT, NET, CHECK | yes | nothing written (only otadata/NVS "storage"); boot legacy |
| COUNTDOWN (30 s) | yes | same: no staging yet, legacy intact (both slots); boot legacy |
| SELFCOPY (app1 only) | no (ignored) | point of no return: legacy app0 is overwritten by the bridge copy; failure -> stays in the bridge, reset redoes the copy |
| STAGE | no (ignored) | legacy gone (app1 overwritten by staging, or app0 by the self-copy); failure after 3 tries -> stays in the bridge (reset retries, no countdown) |
| FINISH | no | IRAM finisher, see the power-loss table |

STAGING (and for app1 SELFCOPYING) is written only after the countdown. A boot with a journal state SELFCOPYING..COPIED
resumes without countdown and without "boot legacy" (cancel button hidden); a mismatching journal/slot starts over.

**Dry run** (`CONFIG_BRIDGE_DRY_RUN=y`, default in sdkconfig.defaults; mandatory for the first hardware test): everything runs
(precheck, otadata -> bridge, import + "storage" blobs + marker, network, manifest, plan print, full download + SHA/header
checks, warning + countdown) but **no flash write to app/scratch/journal** (deviation from the brief "stage into scratch":
scratch overlaps the legacy LittleFS, writing it would break the legacy fallback). Then it logs `DRY RUN: would finish` and
sets otadata back to the legacy slot + reboots. A rejected plan (e.g. bridge too big) is logged and the dry run continues.
Real run: `idf.py menuconfig` -> XZG migration bridge -> uncheck dry run.

**Manifest URL:** Kconfig `BRIDGE_MANIFEST_URL` (default `https://github.com/xyzroe/XZG_esp-idf/releases/latest/download/manifest.json`;
"latest" is pinned to `releases/download/<tag>/<file>` for the app). Runtime override (plain http allowed only here): NVS
namespace `bridge`, key `manifest_url` (string), or open `http://<bridge-ip>/?manifest=http://<host>:8080/manifest.json`
(saved to NVS, bridge restarts; empty value clears). Local server for the hardware test:
`tools/bridge/test/serve.py [--bin ../../build/XZG_esp-idf.bin] [--port 8080]` (fake manifest with the real size/sha256).
Note 2026-12-05: the GitHub `latest/download/manifest.json` URL still returns 404 (no release with a manifest yet).

**TLS:** custom bundle `certs/github_roots.pem` (USERTrust/Sectigo for github.com, ISRG X1/X2 for
release-assets/objects.githubusercontent.com, DigiCert spare), TLS 1.2 client only; regenerate when GitHub changes CAs.

**Payload:** `tools/bridge/gen_payload.sh [<main build dir>]` copies the target bootloader and partition table into
`payload/` (embedded via EMBED_FILES). Current (main repo build of 2026-12-02):
- `bootloader.bin` 25984 B sha256 `cb8b8b3f8d983fa6b977b9c3e7bf9c0f98430c66626aac8b92cf3a4ca192da65`
- `partition_table.bin` 3072 B sha256 `a48319c64c05d7787cfcc07ade4acb3d335b713fb84126ae43d39d40c70b6290`

**Size: 0xE3800 (931,840 B), limit FP_BRIDGE_MAX 0x100000 (owner decision 2026-12-05; was 0xC0000).** Wi-Fi libs ~300 KB + PSA/TLS ~130 KB;
mbedTLS/Wi-Fi/libc trims in sdkconfig.defaults saved ~80 KB; no further Kconfig-only cuts without behaviour loss. Headroom to the
0x100000 limit: 0x1C800 (~114 KB). `fp_make_plan` rejects bridges > FP_BRIDGE_MAX; the build fails above it (size_gate.cmake).

## WP3g: rollback recovery

See MIGRATION.md "After migration: rollback and recovery" (`main/recovery.c`, `test/test_recovery.c`, NVS `bridge/bounce`, `POST /reinstall`, `POST /retry`).
