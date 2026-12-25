# XZG migration bridge

Moves an ESP32 with the old XZG firmware (Arduino, **layout A**) or with an XZG_esp-idf build that still has an older partition table to
the new flash layout (docs/PARTITIONS.md) over the network. It is uploaded through the update page of the old firmware, installs the permanent loader, and the loader installs the app and the web files.
ESP32 only. The same project with `XZG_PROFILE=loader` is the loader itself: docs/LOADER.md.
User and tester view (flow, settings mapping, limits, release checklist): docs/MIGRATION_FROM_LEGACY_XZG.md. Hardware results
of all parts: docs/TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md.

Layout A: nvs 0x9000/0x5000, otadata 0xE000, app0 0x10000/0x140000, app1 0x150000/0x140000, spiffs 0x290000/0x160000, coredump
0x3F0000/0x10000. Releases 20240914 and 20261115 have exactly this table.

Older IDF tables (`FP_SRCS` in `main/flash_plan.c`; every entry with type, offset, size and label has to match). nvs, otadata and app0 are
at the same place in all of them. Any other table is refused and the old firmware starts again.

| Table (git history) | app0 size | app1 | littlefs | coredump | Journal | Target |
|---|---|---|---|---|---|---|
| `partitions.csv`, first version | 0x140000 | 0x150000 | 0x290000 | 0x3E0000 | 0x3F0000 | 4, 8, 16 MB |
| `partitions.csv` | 0x190000 | 0x1A0000 | 0x330000 | 0x3E0000 | 0x3F0000 | 4, 8, 16 MB |
| `partitions_4mb_zb.csv` (one slot: the bridge only over USB) | 0x320000 | - | 0x330000 | 0x3E0000 | 0x3F0000 | 4, 8, 16 MB |
| `partitions_8mb.csv` | 0x300000 | 0x310000 | 0x610000 | 0x7E0000 | 0x7F0000 | 8, 16 MB |
| `partitions_8mb_esp32_zb.csv` | 0x390000 | 0x3A0000 | 0x730000 | 0x7E0000 | 0x7F0000 | 8, 16 MB |

Differences to layout A:
- The settings are in NVS `storage` in the new format already: no import, nothing erased.
- On a flash bigger than the old table everything new lies above it. With the bridge in app0 the old firmware in app1 stays whole until the
  last step; a restart then begins again with the countdown instead of going on.
- A table for 8 MB on a chip whose id says less, or cannot be read: refused.
- Zigbee data of the old firmware was in its web FS and is not carried over (`persist` starts blank): the coordinator adopts the network that is
  stored in the radio, the device list is empty.

## Files
| File | Content |
|---|---|
| `main/flash_plan.{c,h}` | pure: layout choice, ranges and overlap check, table check, what to do after a restart, journal, otadata |
| `main/flash_writer.{c,h}` | flash access: size detection, verified writes, IRAM finisher |
| `main/bridge_core.{c,h}` | the sequence after the point of no return; same code on the device and in the simulation |
| `main/bridge_main.c`, `bridge_sm.c`, `web.c` | import, network, countdown, retries, status page |
| `web/bridge.html`, `web/page.css`, `web/pack.py`, `web/preview.py` | the page; look shared with the loader page (`web/loader.html`); packing at build time; preview without a board |
| `main/manifest.c`, `fetch.c`, `http_open.c` | release manifest schema 2, downloads |
| `main/legacy_*.c` | old settings, see [MIGRATION.md](MIGRATION.md) |
| `payload/`, `main/payload.c` | bootloader and table for 4, 8 and 16 MB, single-core bootloader for 4 MB, embedded (zlib) |

## Build
    . ~/esp/idf_env_x64.sh
    for m in 4 8 16; do tools/build_variant.sh esp32-${m}mb bootloader partition-table; done
    tools/build_variant.sh esp32-4mb-solo bootloader partition-table
    tools/bridge/gen_payload.sh                        # payload/ from build-esp32-{4,8,16}mb and -4mb-solo, checks size and header
    cd tools/bridge && idf.py -B ../../build-bridge -D BRIDGE_REAL_RUN=1 -D SDKCONFIG=../../build-bridge/sdkconfig build
Without `BRIDGE_REAL_RUN` it is a **dry run**: imports the settings into NVS `storage`, downloads and checks everything, then starts the
old firmware again; no other flash write. Size now 787664 B (6.4 KB of it the page), gate `FP_BRIDGE_MAX` 0x100000, old slot 0x140000.

Release server: `XZG_RELEASE_BASE` (`main/ldr_proto.h`), for tests `-D XZG_RELEASE_BASE=http://<host>:<port>` .
Such a **test build** also accepts plain http and another manifest at run time: `http://<bridge>/?manifest=<url>` (kept in NVS
`bridge/manifest_url`, empty value clears it). A release build has neither: https and the built-in address only.

## Status page
![Countdown, loader download, loader at work, done](../../docs/bridge/page-en.png)

One static page (gzip), en/ru by browser language or button, light/dark by system. It asks `GET /status` (JSON) every second and shows the current step in a list, progress, what to
do or not to do, the last error, the facts of the plan (old table, flash and layout, bootloader sectors that differ, PHY, files), the log since the start (boards without a
serial port) and the imported settings with masked secrets. Messages of the bridge itself are English only.
- `POST /cancel` works until the end of the countdown, `POST /retry` when the page offers "Try again". Same address and calls as before.
- The page stays open over the restarts: the loader answers `/status` as well (`proto` instead of `bridge`), a firmware answers `/partinfo`. So it follows the loader and ends with "Migration done", or
  with "The old firmware is running again".
- A client without `Accept-Encoding: gzip` (curl, `test/hw/gate.py`) gets the same facts as plain HTML without script: `curl http://<ip>/`. The scripts search its texts
  (`State:`, `Point of no return in`, `all files are there`, ...), do not change them.
- `web/preview.py` shows every state on the PC.

## What it does
| Step | Writes | Power cut |
|---|---|---|
| 1 Start: table, journal, NVS and flash content decide what is next | nothing | - |
| 2 Fresh start; new area above the old table: test write at both ends of it | journal | old firmware intact; it or the bridge starts, see Rollback |
| 3 Import of the settings, network, status page | NVS `storage` | same |
| 4 Check: manifest, sizes, all four files on the server, embedded payload | nothing | same |
| 5 Countdown 30 s, the last chance to cancel; then otadata -> bridge and marker `storage/migrated` = **point of no return** | otadata, NVS | same |
| 6 Only if the bridge is in app1: copy to app0, otadata -> app0, restart | app0 | repeated |
| 7 Loader and certs to their final places, SHA-256 of the flash content | new areas | repeated |
| 8 `persist` blank (the app formats only a blank one), first sectors of `littlefs` and coredump blank | new areas | repeated |
| 9 Old settings erased (layout A), loader command written (op 6: app + web files of the same release) | NVS | repeated |
| 10 Everything of 7-9 verified again | journal | repeated |
| 11 Finisher: **bootloader**, **table** | 0x1000-0x9000 | **USB needed**, 0.52-0.57 s in total from an Arduino bootloader, 0.20 s from an IDF one (measured) |
| 12 otadata blank, reset: the bootloader starts the loader | otadata | bridge or loader starts, both continue |
| 13 Loader: app + web files (docs/LOADER.md); the app overwrites the bridge | app0, littlefs | loader repeats |

- **Rollback:** an old firmware with the rollback of IDF (XZG_esp-idf, XZG 20261115 after its own update) starts the bridge on trial. The bridge
  confirms itself only in step 5, so a crash or reset before it brings the old firmware back. Other old firmware: the bridge starts again.
- **Deadline:** no network, no release or a hang for 15 minutes before step 5: the old firmware is started. After step 5: the bridge restarts itself
  after 30 minutes and goes on. Off during the last step.
- **Guards for IDF tables**, checked before the countdown: at most 3 sectors of the installed bootloader may differ (2 are normal; checked again right
  before the last step), at least 100 free NVS entries. Both numbers and the CRC32 of the old bootloader are on the page.
- Ethernet uses the same PHY drivers as the app (`net.c`), also in the loader. The generic driver does not wait after the reset pin goes high; where
  this pin switches the power of the PHY (T-ETH-Lite: RTL8201, GPIO12) the PHY would not answer yet.
- After step 5 there is no way back: failed downloads are repeated with a fresh manifest, the status page stays.
- Before step 11 the bridge checks the loader and the embedded bootloader as complete images (segments, checksum, appended SHA-256, chip,
  revision), and switches Wi-Fi off against current peaks.
- Every failure after step 5 ends on the status page with a "Try again" button (own access point after 60 s without a network).
- On 4 MB the new areas overlap the old app1 and spiffs. On 8 and 16 MB they lie above 4 MB.
- No scratch area: the bridge in app0 (up to 0x110000) and the new areas (from 0x230000) never overlap; `fp_make_plan()` checks it.

### Order of the finisher
Bootloader first. The new bootloader starts the old table as well. The old one checks the table against the 4 MB in its own header and
refuses the 8 and 16 MB tables, so with the table first a cut between the two writes would be fatal there.
Only sectors that differ are written: from an IDF bootloader of the same version the first and the last one. If three attempts fail, the previous content is written back (three attempts) and the page tells which of
the two happened. With the new table in
place bootloader and table are never written again.

GPIO12 is set low before the reset: it is the strapping pin for the flash voltage and drives the PHY power on some boards.

Caches and interrupts are off, all code is in IRAM, all data in DRAM, only `esp_rom_spiflash_*` is used. The three watchdogs are disabled
first: one ROM sector erase can take longer than the 300 ms of the interrupt watchdog.

### Flash size
Size from the flash id (`esp_flash_get_physical_size`), not from the image header (all old images say 4 MB). Unreadable: 4 MB.
Then two checks against chips that hold less than their id says:
1. read only: neither bootloader, table nor the start of an app may show up again at +4 MB / +8 MB (address wrap-around), otherwise the
   smaller layout is used;
2. test write at both ends of the new area above the old table, before the point of no return and after a mirror check of these sectors. If it
   fails: layout of the size the old table has. The space between the two ends is not tested.

The chosen layout is kept in the journal, a restart does not decide again.

### Restart
`fp_next()`:
| Table | Condition | Next |
|---|---|---|
| old, fresh start | the chip has one core (ESP32-SOLO-1) | first look for a release with a single-core build, without a write; none: page with the reason, then the old firmware |
| unknown | | refuse, start the old firmware |
| old | no marker, or journal before the self-copy or DONE | fresh start with countdown |
| old | old settings (IDF tables: always) and a complete old firmware in the other slot: nothing is lost yet, or the old firmware was flashed back over USB | fresh start, leftovers of the earlier run are cleared |
| old | past the point of no return, running from app1 | self-copy (skipped if equal) |
| old | past it, running from app0 | everything verified: finisher; else step 7 |
| new | (the bridge was started again, e.g. "start the app" on the loader page, or a damaged loader) | verified: step 12; else step 7 without touching `persist` |
| new | step 12 was done 3 times and the loader never started (it writes `ldr/lproto` at every start) | page: "Try again" downloads the loader again; a newer release is taken by itself |

**Journal:** two sectors in the old coredump (0x3F0000, 8 MB tables 0x7F0000), used in turn, so a full one is never erased while it holds the state; 32-byte records (magic, state, seq, slot, bridge size, layout, CRC32), the valid one with the highest seq counts. It is in no
range the bridge writes and in no old app slot, on any layout. On a bigger flash it lies inside the new app0, behind any app below 3.9 MB; it is not
needed any more by then.
It says only how far the point of no return is behind; what is missing is decided from the flash. Verified means: SHA-256 of the
loader as noted in NVS `bridge/ldr_*`, a valid certs copy, a complete loader command, blank areas.

## Tests
    tools/bridge/test/run.sh       # cJSON from ../managed_components after one build, or CJSON_DIR=<.../espressif__cjson/cJSON>
`test_bridge_flash.c` runs the real `flash_writer.c` and `bridge_core.c` on an emulated chip and cuts the power inside every erase, page
program and NVS write, then lets a model of the bootloader decide what starts. All six old tables, 4, 8 and 16 MB, bridge in app0 and app1, wrong flash ids,
write protection, failing sectors, damaged downloads and images, a loader the bootloader refuses, old firmware flashed back, several cuts in a row, damaged loader afterwards. Checked: a cut is fatal only inside the bootloader
or table write; nothing outside the planned ranges changes; until the point of no return the old firmware is unchanged; the end state is
always the same. The bootloader is a model, not the real one.

### Hardware: Olizig (.87), ESP32 4 MB, Ethernet, 2026-12-23
`test/hw/hw.py`, release server in the LAN over plain http. PASS = new app runs, all 12 test settings (time zone, NTP, socket port, MQTT) kept.
Reset = EN pulled low through RTS.

| Case | Old firmware | Result |
|---|---|---|
| Full run, bridge in app1 | 20240914, 20261115 | PASS, PASS |
| Full run, bridge in app0 (old firmware updated once before) | 20240914, 20261115 | PASS, PASS |
| Reset in the countdown | 20261115 | starts again with countdown, PASS |
| Reset during the self-copy | 20240914 | PASS |
| Reset during the loader download, three times | 20261115 | PASS |
| Same, once, bridge in app0 | 20240914 | PASS |
| Reset after the old settings were erased; just before the last step; just after it | both | PASS (3 runs) |
| Reset while the loader installs the app, twice | 20261115 | PASS |
| Reset 0.05, 0.25 and 0.45 s after "caches off" (bootloader write) | both | **does not start, USB needed** (3 of 3) |
| Reset at 0.53, 0.60 and 0.65 s (table done, otadata, end) | both | new firmware starts (3 of 3) |
| After a cut at 0.25 s: old firmware flashed over USB, NVS and journal kept, migrated again | both | countdown and new import, PASS (2 runs) |

- New status page, 2026-12-24: one browser page open from the countdown to "Migration done". Cancel in the countdown (20240914: old firmware back), full run from 20240914, full run from
  20261115 with a 404 during the check and a broken loader download: all PASS. The plain text was read by `page()` of `gate.py` at the same time, all its states and facts found.
- Time in the last step: bootloader 449-504 ms, table 47-67 ms, otadata 88-128 ms (no power cut there is fatal). No reset hit the
  table write itself; by design it is fatal too.
- otadata as the old firmware leaves it: VALID or UNDEFINED; 20261115 also NEW after its own update. All handled.

### Hardware: older IDF tables, 2026-12-23
`test/hw/hw_idf.py`: 16 MB board with the 8 MB table (bridge through the OTA of the old build, app0 and app1, resets in every step) and a 4 MB board with the
one-slot table. All PASS; list in docs/TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md, section 4.

`test/hw/gate.py`: the same for a board that can be reached over the network only, nothing starts unless every check holds. T-ETH-Lite (16 MB, RTL8201) migrated
with it on 2026-12-24, 107 s from the upload to the new app; procedure in docs/MIGRATION_FROM_LEGACY_XZG.md, section 8.

**Not tested on hardware:** 8 MB flash, layout A on 16 MB, https and the real release server, Wi-Fi only boards,
other boards than the Olizig and the Sonoff Dongle-M, a loader refused by the bootloader, failing flash sectors, broken NVS (the first two of these three are simulated).
First generation (two app slots, 2026-12): MIGRATION.md.

## Settings import
- `main/legacy_import.{c,h}`: pure mapping layer. `legacy_import_to_json(ops, out)` reads the legacy Preferences namespaces
  (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`) through `struct legacy_kv_ops` and builds the IDF JSON
  blobs (same keys as `main/config.c` / `main/board.c`; absent keys get the IDF defaults). Secrets are never logged:
  `legacy_import_print_masked()` replaces them with `***`. `legacy_erase_legacy_namespaces()` is called by the bridge once, right before the finisher.
- Mapping notes: IANA `timeZone` is copied as is (IDF `timesync.c` converts); ntpServ1/2 move to network-config; dropped: hostname,
  refreshLogs, upd*/autoIns, zbRole/zbFw, wifiPwr/wifiMode/IPv6, hn*; web login/password is mapped 1:1 (harmless, not required).
  hw-config: board name, eth pins/phy/clk, uart1 pins, baud = serialSpeed/9600, tcpPort = socketPort, role Z-Stack (1), misc pins; `tempOffset` sign inverted; unknown board names (legacy `Multi_N`) resolved to candidates from the embedded boards.json.
  status 4 if `board_known` callback says the name is in boards.json, else 3 (UI asks to confirm). Legacy phyType index ->
  IDF name (Arduino enum order: LAN8720, TLK110, RTL8201, DP83848, DM9051, KSZ8041, KSZ8081) is **unverified** (no Arduino headers here).

## Legacy hardware config (LittleFS) and real-device fixture
- Legacy 20240914 devices have **no `hw-config` NVS namespace**; the board lives only in LittleFS `/configHw.json`
  (flat keys = the old hw-config NVS keys: `board`, `addr`, `pwrPin`, `mdcPin`, `mdiPin`, `phyType`, `clkMode`, `zb*Pin`, `btn*`, `led*`, `uartSel*`).
- `legacy_hw_from_json(json, base_ops)` (legacy_import.c): same mapping/status rules as the NVS path; `base_ops` supplies
  system-config values (serialSpeed/socketPort/tempOffset) and `board_known`; NULL -> defaults. Empty board / bad JSON -> NULL (IDF autodetect).
- `main/legacy_lfs.{c,h}`: `legacy_lfs_read_hw(out, max)` mounts partition label `spiffs` (subtype 0x82) **read-only**
  (`joltwallet/littlefs`, `read_only=true`, `format_if_mount_failed=false`), reads `/configHw.json`, unmounts. `bridge_main.c` uses it
  when NVS has no hw-config.
- Fixtures `test/fixtures/` (Olizig test device, legacy 20240914; secrets already `***`): `olizig87_nvs.json` (app namespaces only),
  `olizig87_configHw.json`. `test/test_fixture.c` runs them through the importer (run via `test/run.sh`). Finding: this device has only
  `system-config` and `vpn-config` in NVS (no network-config/mqtt-config/hw-config); the network blob is still produced from system-config keys.
- Extracting fixtures from a dump: NVS = small python page parser (nvs_tool.py needs py>=3.10); LittleFS = `littlefs-python`
  (`LittleFS(block_size=4096, block_count=size/4096)`, load image into `fs.context.buffer`, mount) in a venv outside the repo.
  Legacy LittleFS: block 4096, volume label /lfs2 (Arduino), littlefs v2.
