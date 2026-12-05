# XZG migration bridge (skeleton)

Standalone ESP-IDF project (not part of the normal firmware build). Purpose: OTA migration of legacy XZG (Arduino) devices to
XZG_esp-idf. Only legacy **layout A** is targeted (nvs 0x9000/0x5000, app0 0x10000/0x140000, app1 0x150000/0x140000,
spiffs 0x290000/0x160000). The bridge must fit an A slot (hard limit 0x140000, design limit 0xC0000); `partitions_legacyA.csv`
is used for that size gate only.

## What exists (WP1)
- `main/legacy_import.{c,h}`: pure mapping layer. `legacy_import_to_json(ops, out)` reads the legacy Preferences namespaces
  (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`) through `struct legacy_kv_ops` and builds the IDF JSON
  blobs (same keys as `main/config.c` / `main/board.c`; absent keys get the IDF defaults). Secrets are never logged:
  `legacy_import_print_masked()` replaces them with `***`. `legacy_erase_legacy_namespaces()` exists but is NOT called yet.
- `main/bridge_main.c`: inits NVS, dry-run import, prints the masked JSON, idles. No network, no writes.
- Mapping notes: IANA `timeZone` is copied as is (IDF `timesync.c` converts); ntpServ1/2 move to network-config; dropped: hostname,
  refreshLogs, upd*/autoIns, zbRole/zbFw, wifiPwr/wifiMode/IPv6, hn*; web login/password is mapped 1:1 (harmless, not required).
  hw-config: board name, eth pins/phy/clk, uart1 pins, baud = serialSpeed/9600, tcpPort = socketPort, role raw, misc pins.
  status 4 if `board_known` callback says the name is in boards.json, else 3 (UI asks to confirm). Legacy phyType index ->
  IDF name (Arduino enum order: LAN8720, TLK110, RTL8201, DP83848, DM9051, KSZ8041, KSZ8081) is **unverified** (no Arduino headers here).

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
  4 KB (design limit 0xC0000 -> max staged 0x70000). Bridge in app0: no overlap, nothing staged, but staging overwrites legacy app1.
  Bridge in app1 (0x150000): image bytes 0..0x70000 go to scratch, the rest direct; legacy app0 stays intact as fallback.
  The main firmware must (re)format littlefs on first boot (scratch content is garbage for it).
- **Journal**: sector 0x3F0000 (legacy coredump; inside target coredump, which the main fw erases when needed). Append-only 32-byte
  records (magic, state, seq, slot, image size, staged CRC, CRC32); last valid wins; torn records skipped. States:
  NONE, PRECHECKED, STAGING, STAGED, SAFE_SET, COPIED, TABLE, BOOTLOADER, DONE. Flash truth (table kind, bootloader bytes,
  staged CRC) overrides the journal in `fp_resume`; unknown table -> nothing is ever written.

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
| precheck, staging, staged | bridge (re-plan, restart stream) | bridge |
| set safe target | bridge | legacy app0 or bridge (both valid) |
| overlap copy (COPIED) | n/a (nothing staged) | legacy app0 (bridge is being overwritten) |
| **table write (~50 ms)** | **brick, USB** | **brick, USB** |
| after table | bridge (= new app0 0x10000), resumes at TABLE/BOOTLOADER | legacy image in new app0 (FS gone); re-upload bridge |
| **bootloader write (~150 ms)** | **brick, USB** | **brick, USB** |
| otadata (DONE) | either entry: final image (state NEW) or previous selection | same |
| final image fails first boot | new 6.1.1 rollback bootloader returns to the previous otadata entry | same |

## Status / not done
Not covered: WP3 network/stream source, calling `fw_*` from `app_main`, reading `/lfs2/configHw.json` (20240914 file-based hw config), flashing on a real legacy device (all unverified on hardware), CI size gate.

## WP3a: legacy hardware config (LittleFS) and real-device fixture
- Legacy 20240914 devices have **no `hw-config` NVS namespace**; the board lives only in LittleFS `/configHw.json`
  (flat keys = the old hw-config NVS keys: `board`, `addr`, `pwrPin`, `mdcPin`, `mdiPin`, `phyType`, `clkMode`, `zb*Pin`, `btn*`, `led*`, `uartSel*`).
- `legacy_hw_from_json(json, base_ops)` (legacy_import.c): same mapping/status rules as the NVS path; `base_ops` supplies
  system-config values (serialSpeed/socketPort/tempOffset) and `board_known`; NULL -> defaults. Empty board / bad JSON -> NULL (IDF autodetect).
- `main/legacy_lfs.{c,h}`: `legacy_lfs_read_hw(out, max)` mounts partition label `spiffs` (subtype 0x82) **read-only**
  (`joltwallet/littlefs`, `read_only=true`, `format_if_mount_failed=false`), reads `/configHw.json`, unmounts. `bridge_main.c` uses it
  when NVS has no hw-config. Bridge size 0x298C0 (limit 0xC0000).
- Fixtures `test/fixtures/` (Olizig test device, legacy 20240914; secrets already `***`): `olizig87_nvs.json` (app namespaces only),
  `olizig87_configHw.json`. `test/test_fixture.c` runs them through the importer (run via `test/run.sh`). Finding: this device has only
  `system-config` and `vpn-config` in NVS (no network-config/mqtt-config/hw-config); the network blob is still produced from system-config keys.
- Extracting fixtures from a dump: NVS = small python page parser (nvs_tool.py needs py>=3.10); LittleFS = `littlefs-python`
  (`LittleFS(block_size=4096, block_count=size/4096)`, load image into `fs.context.buffer`, mount) in a venv outside the repo.
  Legacy LittleFS: block 4096, volume label /lfs2 (Arduino), littlefs v2.
