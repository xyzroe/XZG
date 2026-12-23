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
| `app0` | app / ota_0 | 0x10000 / 0x220000 (2176 KB) | 0x10000 / 0x5A0000 (5632 KB) | 0x10000 / 0xCA0000 (12736 KB) |
| `loader` | app / factory | 0x230000 / 0xC0000 (768 KB) | 0x5B0000 / 0xC0000 | 0xCB0000 / 0xC0000 |
| `persist` | data / 0x41 | 0x2F0000 / 0x40000 (256 KB) | 0x670000 / 0x80000 (512 KB) | 0xD70000 / 0x100000 (1 MB) |
| `littlefs` | data / littlefs (0x83) | 0x330000 / 0xB0000 (704 KB) | 0x6F0000 / 0xF0000 (960 KB) | 0xE70000 / 0x170000 (1408 KB) |
| `coredump` | data / coredump | 0x3E0000 / 0x1C000 | 0x7E0000 / 0x1C000 | 0xFE0000 / 0x1C000 |
| `certs` | data / 0x40 | 0x3FC000 / 0x4000 | 0x7FC000 / 0x4000 | 0xFFC000 / 0x4000 |

This table is generated from the CSVs: `IDF_PATH=... python3 tools/test/ptable_test.py --md` (paste the output here after a change).

### Rules the sizes come from
| Partition | Rule | Result |
|---|---|---|
| `nvs`, `otadata`, start of `app0` | fixed: 0x9000/0x5000, 0xE000/0x2000, app0 at 0x10000 | same as the older IDF tables, so settings survive a flash without erase |
| last 128 KB | `coredump` 0x1C000 + `certs` 0x4000, at the end of every table | same on all sizes |
| `loader` | larger loader binary x 1.1, rounded **up to 64 KB**. Planning value: S3 685,248 B x 1.1 = 753,773 -> 0xC0000. 64 KB rounding because the slot can never grow over the air | 0xC0000 everywhere; CI build 2026-12-23: ESP32 678,032 B (86.2 %), S3 687,152 B (87.4 %) |
| `persist` | flash / 16 | 256 KB / 512 KB / 1 MB |
| `littlefs` | ceil64K(1.3 x web files) + flash / 16, with web files = 524,288 B at planning time | 0xB0000 / 0xF0000 / 0x170000. Web files are smaller today (311,615 B, 43.2 % of the 4 MB slot); the tables are not changed for that |
| `app0` | all the rest | 53 % / 70 % / 79 % of the flash; app 77.7 % (ESP32) and 76.3 % (S3) full on 4 MB |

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

## Variants
Name = chip + flash size: `esp32-4mb`, `esp32-8mb`, `esp32-16mb`, `esp32s3-4mb`, `esp32s3-8mb`, `esp32s3-16mb` (compile definition `XZG_VARIANT`).
- Config = `sdkconfig.defaults` + `sdkconfig.defaults.<chip>` + `sdkconfig.flash<4|8|16>`. Build: `tools/build_variant.sh <variant> [idf.py args]` into `build-<variant>/`. A build modifies no tracked file (`git describe --dirty` stays clean): the component manager works on `build-<variant>/dependencies.lock` (copied from the tracked pins on first build; to bump pins on purpose, copy it back), `tools/web/yarn.lock` is restored after npm, sdkconfig/fs_data are ignored.
- PSRAM is detected at start in every variant. S3 images use quad PSRAM mode, the two `-octal` variants use octal mode (below).
- IDF would flash the app into the factory slot; the top-level `CMakeLists.txt` moves it to app0 for `flash`, `app-flash`, `merge-bin` and `flasher_args.json`.
- `idf.py flash` does not write the loader or the certs. With a blank otadata the bootloader tries the factory slot first and
  falls back to app0, so a board without a loader still starts.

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

## Loader handoff (NVS namespace `ldr`, protocol 2)
Keys and values: `main/ldr_proto.h`. The app or the bridge writes the command (`op` last) and starts the factory partition;
the loader writes `state`, `done`, `err`, `msg`; the app publishes and erases them at its next start.
- New in protocol 2: op 6 (app + web FS in one command), op 7 (recovery after a crash loop), `tok`, `done`, `cand_*`.
- The app sends op 1 (release), 2 (upload) and 7. It writes a token only with op 2, where the page receives it. With op 1 and 7 nobody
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
