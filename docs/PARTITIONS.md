# Flash layout, loader handoff and the API fields around them

Contract for the app, the loader, the bridge, the release tools and the web UI. Constants live in two headers without
IDF includes: `main/xzg_parts.h` (names, subtypes, layouts) and `main/ldr_proto.h` (NVS keys, operations, release location).
Everything below is implemented (branch `feat/persist-loader`, 2026-12-23). The overview - what each area is for, boot and
update flow, limits - is [STORAGE_AND_UPDATES.md](STORAGE_AND_UPDATES.md); what was tested on hardware:
[TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md](TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md).

## Tables
`partitions_4mb.csv`, `partitions_8mb.csv`, `partitions_16mb.csv`; the same for ESP32 and ESP32-S3. The table is at 0x8000,
the bootloader at 0x1000 (ESP32) or 0x0 (ESP32-S3). The same values are in `main/xzg_parts.h` (`XZG_LAYOUTS`).

| Partition | type / subtype | 4 MB: offset / size | 8 MB | 16 MB |
|---|---|---|---|---|
| `nvs` | data / nvs | 0x9000 / 0x5000 | same | same |
| `otadata` | data / ota | 0xE000 / 0x2000 | same | same |
| `app0` | app / ota_0 | 0x10000 / 0x220000 | 0x10000 / 0x420000 | 0x10000 / 0x9A0000 |
| `loader` | app / factory | 0x230000 / 0xC0000 | 0x430000 / 0xC0000 | 0x9B0000 / 0xC0000 |
| `persist` | data / 0x41 | 0x2F0000 / 0x40000 | 0x4F0000 / 0x200000 | 0xA70000 / 0x400000 |
| `littlefs` | data / littlefs (0x83) | 0x330000 / 0xB0000 | 0x6F0000 / 0xF0000 | 0xE70000 / 0x170000 |
| `coredump` | data / coredump | 0x3E0000 / 0x1C000 | 0x7E0000 / 0x1C000 | 0xFE0000 / 0x1C000 |
| `certs` | data / 0x40 | 0x3FC000 / 0x4000 | 0x7FC000 / 0x4000 | 0xFFC000 / 0x4000 |

This table is generated from the CSVs: `IDF_PATH=... python3 tools/test/ptable_test.py --md` (paste the output here after a change).

### Rules the sizes come from
| Partition | Rule | Result |
|---|---|---|
| `nvs`, `otadata`, start of `app0` | fixed: 0x9000/0x5000, 0xE000/0x2000, app0 at 0x10000 | same as the older IDF tables, so settings survive a flash without erase |
| last 128 KB | `coredump` 0x1C000 + `certs` 0x4000, at the end of every table | same on all sizes |
| `loader` | larger loader binary x 1.1, rounded **up to 64 KB**. Planning value: S3 685,248 B x 1.1 = 753,773 -> 0xC0000. 64 KB rounding because the slot can never grow over the air | 0xC0000 everywhere; CI build 2026-12-23: ESP32 678,032 B (86.2 %), S3 687,152 B (87.4 %) |
| `persist` | 4 MB: flash / 16; 8 and 16 MB: flash / 4 (2026-12-24, Zigbee DB + OTA images for end devices in `/persist/zbota`) | 256 KB / 2 MB / 4 MB |
| `littlefs` | ceil64K(1.3 x web files) + flash / 16, with web files = 524,288 B at planning time | 0xB0000 / 0xF0000 / 0x170000. Web files are smaller today (311,615 B, 43.2 % of the 4 MB slot); the tables are not changed for that |
| `app0` | all the rest; on 8/16 MB at least 2 x the largest app (`ptable_test.py`) | 2176 KB / 4224 KB / 9856 KB; largest app 2026-12-24: 1,739,360 B (esp32-16mb) = 78 % / 40 % / 17 % |

- On 4 MB `littlefs` and `coredump` keep the offsets of the older tables (0x330000, 0x3E0000), so the bridge journal at
  0x3F0000 stays valid.
- App partitions must be 64 KB aligned; all offsets and sizes are multiples of 4 KB, no gaps or overlaps (`ptable_test.py`).

Rules:
- Find data partitions by label **and** subtype. Never use the first partition of subtype 0x83.
- `persist` is a LittleFS mounted at `/persist` (Zigbee data in `/persist/zb`). No update writes or erases it. It is
  formatted only when it is blank; a corrupt `persist` keeps its data.
- `littlefs` holds only the web pages (`/fs_data`) and is replaced by every FS update.
- `idf.py flash` writes neither the loader nor the certs (see below). `-full.bin` at 0x0 erases nvs and persist: clean
  install only. `flash.json` of a release lists the files for a flash that keeps both.
- Check: `IDF_PATH=... python3 tools/test/ptable_test.py [build dirs]` (IDF parser, rules, `xzg_parts.h`, and with build
  dirs the binary table of each build). Runs in CI for every app variant.

## Design note: larger `persist` (2026-12-24, branch `feat/persist-2mb`)
Why: `persist` holds the Zigbee DB and now OTA images for end devices (`/persist/zbota`, often 200-600 KB per image);
512 KB / 1 MB were too small. `app0` was far too large (5.6 MB / 12.6 MB for a 1.7 MB app).

| | 8 MB before | 8 MB after | 16 MB before | 16 MB after |
|---|---|---|---|---|
| `app0` | 0x10000 / 0x5A0000 (5632 KB) | 0x10000 / 0x420000 (4224 KB) | 0x10000 / 0xCA0000 | 0x10000 / 0x9A0000 (9856 KB) |
| `loader` | 0x5B0000 | 0x430000 | 0xCB0000 | 0x9B0000 |
| `persist` | 0x670000 / 512 KB | 0x4F0000 / **2 MB** | 0xD70000 / 1 MB | 0xA70000 / **4 MB** |
| `littlefs`, `coredump`, `certs` | unchanged | unchanged | unchanged | unchanged |

- `persist` grows downwards: everything from `littlefs` up keeps its offset and size, so release web images, the coredump
  and the certs are the same; only `app0` shrinks and `loader` + `persist` move. App margin: 4224 KB = 2.4 x the largest
  app (1,739,360 B); `ptable_test.py` fails if an 8/16 MB `app0` gets below 2 x that size.
- **4 MB is not changed** (owner decision): the app already uses 78 % of its 2176 KB slot, no room to give.
- **No compatibility with the old 8/16 MB tables and no data migration** (owner decision 2026-12-24: only our test boards
  carry them). The app, the loader and the update manifest know only the new layouts; a board on the old table must be
  moved to the new one (below). Its `persist` (Zigbee DB) is erased: the Zigbee devices must be paired again.
- The only code for the move: the bridge knows the two old loader tables as sources (`FP_SRCS`, `ldr_off`), so a board
  without USB can be moved over the network. It treats them like the older IDF tables: new loader, certs, blank
  `persist`, table + bootloader in the finisher (same 0.6 s unrecoverable window as every bridge migration).

### Moving a board to the new table
Before (every board): remove the Zigbee devices from the network (leave / remove through the coordinator, e.g. in Z2M or
ZHA), otherwise they stay orphaned on the old network key and PAN; note the channel/PAN if wanted.
- **USB path (.80 S3 8 MB, .82 16 MB, .79 T-ETH-Lite; .87 is 4 MB and needs nothing):** clean install: `-full.bin` of the new
  build at 0x0 (or `tools/build_variant.sh <variant> erase-flash flash` + loader + certs, see `flash.json`). nvs is erased
  too: Wi-Fi/Ethernet/MQTT settings again.
- **Network path (.86 has no USB; .79 and .80 may also use it):** with the bridge, as for a legacy board
  ([tools/bridge/MIGRATION.md](../tools/bridge/MIGRATION.md)): `POST /app/boot?label=loader` with `X-Confirm: loader`,
  upload the bridge `.bin` on the loader page; the bridge recognizes the old table (the two 20261223 loader tables are
  kept in `FP_SRCS` only for this), writes loader, certs, the new table and the bootloader, then installs the app and the
  web files. NVS is kept, `persist` is blank. Keep the power on during the finisher.
After (every board): check `/partinfo` (persist 2 MB / 4 MB, `persistState` `ok`), enable permit join and pair the Zigbee devices again.

## Variants
Name = chip + flash size: `esp32-4mb`, `esp32-8mb`, `esp32-16mb`, `esp32s3-4mb`, `esp32s3-8mb`, `esp32s3-16mb`, plus `-octal` (S3 only) or `-solo` (`esp32-4mb-solo`) (compile definition `XZG_VARIANT`).
- Config = `sdkconfig.defaults` + `sdkconfig.defaults.<chip>` + `sdkconfig.flash<4|8|16>`. Build: `tools/build_variant.sh <variant> [idf.py args]` into `build-<variant>/`. A build modifies no tracked file (`git describe --dirty` stays clean): the component manager works on `build-<variant>/dependencies.lock` (copied from the tracked pins on first build; to bump pins on purpose, copy it back), `tools/web/yarn.lock` is restored after npm, sdkconfig/fs_data are ignored.
- PSRAM is detected at start in every variant. S3 images use quad PSRAM mode, the two `-octal` variants use octal mode (below).
- IDF would flash the app into the factory slot; the top-level `CMakeLists.txt` moves it to app0 for `flash`, `app-flash`, `merge-bin` and `flasher_args.json`.
- `idf.py flash` does not write the loader or the certs. With a blank otadata the bootloader tries the factory slot first and
  falls back to app0, so a board without a loader still starts.
- **TLS roots only in `certs`.** The app image has no roots (empty ESP-IDF bundle, `main/no_roots.pem`); at boot
  `main/tls_roots.c` reads the partition (`tools/bridge/main/certs.c`, shared with the loader) and hands the roots to the
  bundle, so every https user (updates, radio firmware, Zigbee library) trusts exactly the loader's roots. Every way onto
  the new layout writes valid certs: `-full.bin`, `flash.json`, the migration bridge (it keeps its own built-in roots), and
  an install by the loader needs them already. Only a bare `idf.py flash` on a blank chip leaves `certs` empty: https then
  fails with "no TLS roots (certs partition empty)"; flash `xzg-certs-<tag>.bin` (or `tools/bridge/mkcerts.py
  tools/bridge/certs/loader_roots.pem certs.bin 1`) at the `certs` offset. Check of the images: `tools/test/app_roots_test.py`.

### S3 octal PSRAM variants (`esp32s3-8mb-octal`, `esp32s3-16mb-octal`) - UNTESTED on hardware
Build: `tools/build_variant.sh esp32s3-16mb-octal` = the plain S3 config + `sdkconfig.defaults.s3octal` (`SPIRAM_MODE_OCT`, 80 MHz,
`SPIRAM_IGNORE_NOTFOUND`; flash stays quad DIO 40 MHz). Same tables as the plain S3 sizes, own manifest entries, `XZG_VARIANT` ends in `-octal`.
Only for modules with QUAD flash + OCTAL PSRAM (N8R8, N16R8, N16R8V). Not for modules with octal (OPI) flash. No 4 MB octal variant exists.
No octal board was available: CI builds both and checks table, sizes and sdkconfig (`tools/test/ptable_test.py`), nothing ran.
Risks: (1) IDF cannot detect quad or octal at run time; a board of the other kind runs this image without PSRAM at best (with
`IGNORE_NOTFOUND` the init failure is not fatal) and the octal init that fails on a quad module can leave the shared MSPI pins in a state
that does not recover until reset. (2) The ROM/bootloader stage is the plain quad one; octal PSRAM is initialised by the app start code,
so a wrong image cannot brick the board, a USB re-flash always works. (3) Timing tuning at 80 MHz is chip-revision dependent (S3 rev
0.x vs 1.x): first boot may print MSPI tuning lines; if the board crashes at start, check the console. (4) The loader and the bridge are
quad/no-PSRAM and work on octal boards. (5) Updates keep the variant (`XZG_VARIANT`), so a wrong choice can only be made once, when flashing by USB: pick `-octal` only for octal PSRAM modules.

### Single-core variant (`esp32-4mb-solo`)
For the ESP32-SOLO-1 and other modules with the ESP32-S0WD (one core, 160 MHz, 4 MB). A dual-core image aborts at the start on them.
Build: `tools/build_variant.sh esp32-4mb-solo` = `esp32-4mb` + `sdkconfig.defaults.solo` (`FREERTOS_UNICORE`). Same table and web files.
- **Choice:** app, loader and bridge read the number of cores from the eFuse (`esp_chip_info`) and append `-solo` to the variant name on one core.
  No such entry in the manifest = no update. A dual-core board that runs the solo image (wrong file over USB) gets the normal image with its next update.
- **Guard:** chip id and project name are the same for both builds, so every image carries the number of cores it was built for (`main/xzg_cores.h`,
  8 bytes behind the app descriptor, offset 288). The loader compares it with the chip before the erase, for downloads and uploads. No record
  (releases up to 20261225) counts as dual-core. Only USB can still put the wrong app on a board: solo on dual-core runs (on one core),
  dual-core on solo ends on the loader page, *Install latest release* there takes the right one.
- **Loader** (one binary for both kinds) and **bridge** are single-core builds. `make_release.py` refuses a release where record, sdkconfig and name
  of an app differ, or where loader or bridge are not single-core builds, and writes `loaders.<chip>.cores`. The bridge migrates a single-core chip only if
  `loaders.esp32.cores` is 1 and `esp32-4mb-solo` exists; before the last step it checks the record of the loader in the flash again.
- **Loader updates** by the app: on one core a manifest loader without `cores` 1 is left alone.
- **Bootloader:** the bridge embeds the one of the solo build for these chips. The solo bootloader starting a dual-core app was tested (update below).

Tested on a dual-core ESP32 4 MB (Olizig, Ethernet), 2026-12-25:
- The released image set over USB: starts as "Unicore app", online update replaces it with `esp32-4mb`; the loader refuses an upload of the solo app.
- Test builds that report one core: migration from 20240914 to the solo app; refusal before a write when the release has no solo variant (bootloader, table and
  old app unchanged, old firmware starts again); the loader refuses an upload of the dual-core app.
- Same board, solo / dual image: free heap after the start 148 / 131 KB, with the Bluetooth proxy on 59 / 43 KB. Page files in three parallel loops: median 0.24 / 0.27 s,
  CPU 98 / 70 %; with the proxy on the slowest request took 1.4 / 1.8 s.
Reported by a user on a real single-core chip (UZG-01, ESP32-S0WD, [#253](https://github.com/xyzroe/XZG/issues/253), 2026-12-30): web installer over USB picked the solo
variant, bootloader, loader and app start, ZHA over the serial bridge works, update 20261228 -> 20261230.

Not tested: the migration bridge on a real single-core chip, MQTT and the local coordinator on it, Wi-Fi, load from Zigbee, TLS and Bluetooth clients together, a run of days.

## Loader handoff (NVS namespace `ldr`, protocol 2)
Keys and values: `main/ldr_proto.h`. The app or the bridge writes the command (`op` last) and starts the factory partition;
the loader writes `state`, `done`, `err`, `msg`; the app publishes and erases them at its next start.
- New in protocol 2: op 6 (app + web FS in one command), op 7 (recovery after a crash loop), `tok`, `done`, `cand_*`.
- The app sends op 6 (release with web files that differ from the running ones, loader `lproto` >= 2), op 1 (release otherwise),
  2 (upload) and 7. It writes a token only with op 2, where the page receives it. With op 1 and 7 nobody
  would know the token, so the recovery page would be locked.
- A command counts for **one start** of the loader ([LOADER.md](LOADER.md), "One start per command"). `from` = start of the ELF SHA-256 of the app
  that wrote the command; another valid app in `app0` makes the command void.
- `cand_*` = what the loader installed last. The app copies it to `last_*` after 10 minutes of uptime, so `last_*` always works.
- `good_ver`, `good_size`, `good_sha` = the build that last ran for 10 minutes, release or not (SHA-256 of the `.bin` file). Shown on the loader page; no copy of the image exists.
- `crash` = private to the app: crash resets of the running build without 10 minutes of uptime in between (5 = op 7).
- With `tok` set, every POST to the loader needs the header `X-Ldr-Token: <tok>`. The token stays valid until the app starts again.
- Release location: `XZG_RELEASE_BASE`, one constant. Local server: `-D XZG_RELEASE_BASE=http://<host>:<port>`.

## API fields for the web UI
Units are those of the existing neighbours: `esp*Size/Used/Min/Block` and `persist*` in KB, `espFlashSize` and `espPsram` in MB,
`/partinfo` in bytes.

### `GET /api?action=1&param=root`
| Field | Status | Meaning |
|---|---|---|
| `espFsSize`, `espFsUsed` | exists | web FS (`littlefs`) |
| `persistSize`, `persistUsed` | exists | `persist` partition; both 0 when it is not mounted |
| `persistState` | exists | `ok`, `missing` (no such partition), `corrupt` (not mounted, data kept, not formatted; Zigbee data on the web FS meanwhile) |
| `espPsram` | exists | PSRAM chip found at start, 0 = none |
| `espPsramHeapSize`, `espPsramHeapUsed` | exists | mapped and usable; ESP32 maps at most 4096 KB of an 8 MB chip |
| `espPsramType` | exists | 1 = PSRAM in package (D0WDR2-V3, PICO-V3-02), 2 = external chip or none (WROVER-like modules) |
| `espPsramPkg` | exists | ESP32-S3: MB of in-package PSRAM according to eFuse, else 0 |

PSRAM text (web UI, commit 1a19bb4): `espPsram` = 0 and `espPsramPkg` = 0: "none". `espPsram` = 0 and `espPsramPkg` > 0: "N MB present, not usable
with this image" (octal PSRAM, the images use quad mode). `espPsramHeapSize` clearly below `espPsram` x 1024: "8 MB, 4 MB usable".
Otherwise "N MB". The heap is always a little smaller than the chip: compare whole MB, rounded up.

### `GET /partinfo`
| Field | Status | Meaning |
|---|---|---|
| `app` | exists | array with one entry, `app0`; entry fields as today |
| `loader` | exists | same fields as an `app` entry, plus `proto` (loader protocol, 0 = unknown) |
| `parts` | exists | array of `{"label","type","sub","addr","size"}`: `type`/`sub` numbers, `addr` hex string as in `app`, `size` bytes |

### Restart into the loader
`POST /app/boot?label=loader` with the header `X-Confirm: loader`: `curl -X POST -H 'X-Confirm: loader' 'http://<ip>/app/boot?label=loader'`.
Without the header, or with an `Origin` that is not this device (scheme aside, host and port as in `Host`), the answer is 403 and nothing
happens. Behind a reverse proxy the proxy has to pass `Host` on. The check: `ldr_boot_req_check()` in `main/ldr_logic.h`.

It answers `{"ok":true,"tok":"<32 hex>"}` and restarts into the loader with op 2. The page then polls the
loader's `GET /status` on the same address and posts the file to `/upload` with the token header. `label=app1` is gone.

Loader `GET /status`: `ver, ip, mac, app, busy, ph, done, total, err, rec, fs, certs, msg`, `proto` (number, tells the page that this is
the loader), `auth` (1 = token needed), `last` (1 = a last good release is known), `op` (pending command, 0 = none), `variant`
(chip + installed table), `good`, `gsha`, `grel`, `gsame`, `crash` (last good build, [LOADER.md](LOADER.md)). The other requests and the behaviour: [LOADER.md](LOADER.md).
