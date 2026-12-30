# Storage and updates (overview)

How the flash of an XZG_esp-idf device is divided, what each area is for, how a start and an update work, and
what the limits are. Details: [PARTITIONS.md](PARTITIONS.md) (tables, API fields), [LOADER.md](LOADER.md) (the loader),
[OTA_UPDATE.md](OTA_UPDATE.md) (updater states, manifest, API, MQTT), [MIGRATION_FROM_LEGACY_XZG.md](MIGRATION_FROM_LEGACY_XZG.md)
(old XZG), [TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md](TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md) (what was tested).
State of 2026-12-23, branch `feat/persist-loader`. Tests on hardware: ESP32 4 MB and ESP32-S3 8 MB only, see the test report.

## 1. Flash layout

| Partition | Type / subtype | For | Survives an update? |
|---|---|---|---|
| bootloader | - (0x1000 on ESP32, 0x0 on ESP32-S3) | starts what `otadata` points to; rollback | yes (only the migration bridge writes it) |
| (partition table) | - (0x8000) | which layout is installed; decides the variant name | yes |
| `nvs` | data / nvs | settings (`storage`), Zigbee network parameters, update state (`fwu/*`), loader commands and results (`ldr`) | yes |
| `otadata` | data / ota | which app to start, its state (new, valid) | yes (blanked by the bridge) |
| `app0` | app / ota_0 | **the only app slot** | no |
| `loader` | app / factory | permanent small firmware that installs the app and the web files | only by the app's loader update |
| `persist` | data / **0x41** | LittleFS at `/persist`: Zigbee data (`/persist/zb`: device records, groups, library cache). More data will follow | **always** |
| `littlefs` | data / littlefs (0x83) | web pages only (`/fs_data`) | no: replaced by every FS update |
| `coredump` | data / coredump | crash dumps | not written by an update |
| `certs` | data / 0x40 | TLS root certificates for the loader (no built-in roots) and the app | only by the app's certs update |

Three tables, one per flash size, the same for ESP32 and ESP32-S3: 4, 8 and 16 MB. Offsets, sizes and the rules they
come from: [PARTITIONS.md](PARTITIONS.md). Zigbee is in every variant.

Look data partitions up by label **and** subtype. Subtype 0x41 for `persist` is deliberate: old code that took "the first
partition of subtype 0x83" as the web file system would otherwise have found the Zigbee data and erased it.

## 2. Why `persist` is its own partition

**Bug (2026-12-22/23, ESP32 4 MB test board):** after a firmware + web update a battery device (LUMI motion sensor) had
disappeared from the Zigbee device list; it came back only after a re-interview with button presses. The mains routers
were back by themselves after 20 s.

| Finding | Evidence |
|---|---|
| Zigbee data lived in the web file system | `.fs_root = "/fs_data/zb"` (main/zigbee_glue.c), records `dev/<ieee>.json`, `groups.json` |
| Every FS update erased the whole partition | `ota_writer_begin()`: `esp_partition_erase_range(part, 0, part->size)`; a USB flash of `littlefs.bin`/`full.bin` does the same |
| It happened often | the app fetches a new FS by itself whenever `fsrev.txt` differs from the last commit touching `websrc/`; 8 such commits on 22-23 Dec |
| Network kept, list lost | network parameters are in NVS, records only in LittleFS |
| Live proof on the 4 MB board | booted 00:53:19; routers `joined` 00:53:39/41, the motion sensor only 01:14:11 (after the button press) |

Why only the battery device needed the button: a frame from an unknown short address makes the coordinator ask for the
IEEE address. Routers answer at once. A sleeping device often does not, and old LUMI devices report their model only when
they join, so the interview never completes. Loading itself drops nothing (unfinished devices are kept).

**Fix**
1. Zigbee data moved to the `persist` partition (component v0.5.4: base path configurable, never formats). The web file
   system holds pages only. No update path opens `persist`: the loader does not write it, the app's FS update erases only
   `littlefs`.
2. A corrupt `persist` is **not** formatted. It is formatted only when it is blank (first use). Otherwise the app runs
   with Zigbee data on the web FS and reports `persistState: "corrupt"`.
3. Second loss path (component v0.5.4, PR #24): a record was deleted before the new one was renamed over it. A power cut
   in between left only the temporary file, which the database skipped. Now: write `.tmp`, fsync, rename in one LittleFS
   commit; a leftover `.tmp` is finished at load or discarded. Component docs: [xzg_zigbee_coordinator docs/memory.md](https://github.com/xyzroe/xzg_zigbee_coordinator/blob/HEAD/docs/memory.md) (separate repository).

## 3. Boot flow

1. Bootloader (0x1000 / 0x0) reads the table at 0x8000 and `otadata`. Normal case: starts `app0`.
2. Blank `otadata`: the factory slot (`loader`) is tried first, then `app0`. A board flashed with `idf.py flash`
   (app only, no loader) therefore starts too.
3. The app does not confirm itself (panic or reset before it is valid): the bootloader marks it invalid and starts the
   loader instead (IDF app rollback).
4. `loader` decides (table in [LOADER.md](LOADER.md)): no command and app + web files complete -> starts the app;
   command -> runs it; a new app that crashed -> last good release, once; otherwise its page.
5. The app at start: mounts `persist` (blank -> format, corrupt -> keep, report), publishes the loader's result
   (`ldr/state`, `err`, `msg`) and erases it, starts Zigbee on `/persist/zb`.
6. 30 s later the app marks itself valid. After 10 minutes of uptime it copies `cand_*` (what the loader installed
   last) to `last_*`: the **last good release**. A build that crashes in between never becomes "last good".
   It also records version, size and SHA-256 of the running build (`good_*`), release or not. That is information for the
   loader page only: no copy of the image is kept, on any flash size.
7. Crash loop of a running app: 5 crash resets (panic, watchdog) without 10 minutes of uptime in between -> the app hands
   over to the loader with op 7 (recover): the last good release is installed, once. The time of the crash does not
   matter: a build either reaches 10 minutes, becomes "last good" and clears the counter, or it gives up. The counter is in
   NVS (`ldr/crash`, written only after a crash), belongs to one build, and is neither cleared nor raised by a normal
   restart or a power cycle. If `app0` already is the last good release, installing it again cannot help: the loader
   shows its page. **A build that is no release (USB, upload) cannot be restored automatically:** without a last good release
   the page opens too, names the last good build and asks for its file ([LOADER.md](LOADER.md), "Page after a crash loop").

## 4. Update flow (one app slot; the loader installs)

The app cannot overwrite itself. It only *hands over*; the loader downloads, checks and writes.

| Step | Who | What |
|---|---|---|
| 1 Check | app | manual (web / MQTT / `cmd=21`) or automatic (`updAutoCheck`: ~2 min after the network is up, then every 24 h). Fetches `<base>/latest/download/manifest.json`, takes its own variant entry |
| 2 Handover | app | checks that the file exists with the announced size, stores the tag (`fwu/tag`), writes the loader command (`op` last), selects the factory slot, restarts. **Op 6** (app url/size/SHA-256 + web FS `fsurl`/`fssize`/`fssha`) when the installed loader reported protocol >= 2 (`ldr/lproto`), the release has a web FS file that exists with its size, and its `rev` differs from the running web files (or they are incomplete). Otherwise **op 1** (app only) |
| 3 Install | loader | downloads into `app0`, checks size, SHA-256 and image (chip, project). The head of the image is written **last**, so a cut or a wrong hash leaves nothing that starts. With op 6 it then writes the web FS (page: "firmware (1/2)", "web files (2/2)"); `done` bits let a retry skip the finished part. Starts the app with state NEW: one restart less, no second download by the app |
| 4 Report | app | reads the loader result, shows it (`GET /api?action=1&param=update`: `error`), erases it |
| 5 Confirm | app | valid after 30 s; last good release after 10 min |

- **Previous version is gone** after the write (one slot). What replaces a rollback: the loader's retries, the last
  good release, and the page (upload).
- **Web files**: a release install sends them with the app (op 6, see 2). The app still updates them itself when they are
  stale (download + hash first, then erase, write, verify; at most 3 attempts per FS revision). That fallback covers: a
  loader that never reported its protocol (`lproto` 0) or an older one, a release without (or with a missing) web FS file,
  a manual app upload, a USB flash of the app only, and a web FS the loader could not write.
- **Op 6 failures**: the FS download fails before the erase (no network, 404): the loader retries (3x, backoff), then the
  manifest of the same release; if the new app and the old web files are both valid it reports FAILED and starts the app,
  which sees `fsStale` and fetches the web files itself. A reset during the FS write: the loader starts again, the
  command is still running (op 6 is never dropped as "intact"), `done` = app, so only the web FS is written again.
  Without working web files the loader does not start the app; it keeps trying, then shows its page (as for op 1).
- **One-time token**: when the app starts the handover for a manual upload (op 2, `POST /app/boot?label=loader` with the header `X-Confirm: loader`), it
  writes `tok`. Every POST to the loader then needs `X-Ldr-Token`; the page gets it from the answer. The token is
  dropped by a power cycle, so a lost page never locks the owner out. With op 1 and 7 there is no token (nobody would know it).
- **A command counts for one start of the loader**: after a reset, a power cycle or a USB flash the app starts if it is complete
  ([LOADER.md](LOADER.md), "One start per command"; exceptions there: crash loop, unfinished migration).
- **A release is taken once** automatically: when it was handed to the loader before and another build runs, only the user starts it again.
- **Download fails** (loader): three attempts (after 5 and 30 s). Old app still complete -> it starts and reports the
  error. Otherwise in turn: the current release, the last good release, the command again. A file with another size or
  SHA-256, or for another device, is not asked for again.
- **Automatic install of a release that crashes**: see 3 (4, 6, 7).
- Upload of an app `.bin` to the app's `POST /update` gets 409: use the loader (the web page does).

Details of the updater (states, forced FS update, counters, API, MQTT): [OTA_UPDATE.md](OTA_UPDATE.md).

## 5. Loader and certificate update

The loader cannot replace itself; the app does it. 45 s after the network is up, once per build (NVS `fwu/ptRev`,
`ptTry`), when the app is confirmed and the web files are current, the app reads the manifest of the release it came
from and compares the loader (flash vs. file) and the certs with it.

| Part | Pass 1 | Pass 2 | Cut in pass 2 |
|---|---|---|---|
| loader | download and hash only | erase, write, verify; the app then learns the new loader protocol | harmless: `otadata` still points to the app, the half-written loader does not verify, the job runs again after the next start |
| certs | download to RAM, check (16 KB = two copies of 8 KB, each with a header, roots and SHA-256) | `ldr_certs_install()`: only the **copy not in use** is written, with a higher sequence number, then checked as active; a wrong size or CRC = give up, other errors = retry | harmless: the old roots stay active, the job runs again |

The app has no roots of its own (docs/PARTITIONS.md): after a certs write it reloads them at once (`tls_roots_reload()`),
so a new root (another mirror CA) counts without a restart. At most 3 loader writes per build; a manual check does not reset the counter. A board without a loader gets one this way.

## 6. Release manifest (schema 2) and variants

`manifest.json` at `<base>/latest/download/`, at most 8192 bytes (`main/fwupdate_manifest.h`).

| Entry | Content |
|---|---|
| top level | `schema` 2, `version`, `tag`, `commit`, `ts`, `notes`, `url` |
| `variants` | one entry per app image: `chip`, `flash`, `app{file,size,sha256,max}`, `fs{file,size,sha256,rev}`, `full{file,size,sha256,offset,erases}` |
| `loaders` | per chip (`esp32`, `esp32s3`): `version`, `proto`, `file`, `size`, `sha256` |
| `certs` | `seq`, `file`, `size`, `sha256` |
| `bridge` | `esp32`: the migration bridge |

No top-level `app`/`fs`: an older firmware reports "unknown schema" instead of fetching an image that does not fit its
table. Schema 1 files with `variants` are still read.

**Variants** (9 app images; name = chip + flash size of the **installed table**, not of the chip):

| Variant | Table | Bootloader at | Hardware status |
|---|---|---|---|
| `esp32-4mb` | partitions_4mb.csv | 0x1000 | tested (ESP32 4 MB, LAN8720) |
| `esp32-8mb` | partitions_8mb.csv | 0x1000 | **UNTESTED with the new table**: the 16 MB board ran an 8 MB image of 2026-12-22 (old table) by OTA; that board has no UART/USB for a clean install |
| `esp32-16mb` | partitions_16mb.csv | 0x1000 | tested (ESP32-D0WDR2 16 MB + 2 MB PSRAM, IP101, EZSP) |
| `esp32s3-4mb` | partitions_4mb.csv | 0x0 | loader tested with the 4 MB table on the 8 MB board (upload, op 6); the app image itself **UNTESTED** |
| `esp32s3-8mb` | partitions_8mb.csv | 0x0 | tested (ESP32-S3 8 MB, W5500) |
| `esp32s3-16mb` | partitions_16mb.csv | 0x0 | **UNTESTED** (build and table check only) |
| `esp32s3-8mb-octal`, `esp32s3-16mb-octal` | as the plain S3 sizes | 0x0 | **UNTESTED** (no octal board) |
| `esp32-4mb-solo` | partitions_4mb.csv | 0x1000 | tested by a user (UZG-01, ESP32-S0WD, [#253](https://github.com/xyzroe/XZG/issues/253)); also runs on a dual-core ESP32 4 MB (one core used) |

Plus 2 loaders (`esp32`, `esp32s3`; one binary per chip for every flash size, it reads the installed table) and 1 bridge
(`esp32`). Size report of CI run 51279715007 (commit d5b8b51):

| Image | Size | Slot | Used |
|---|---|---|---|
| app esp32-4mb / esp32s3-4mb | 1,731,488 B / 1,700,048 B | 2,228,224 B | 77.7 % / 76.3 % |
| app esp32-8mb / esp32s3-8mb | same | 5,898,240 B | 29.4 % / 28.8 % |
| app esp32-16mb / esp32s3-16mb | same | 13,238,272 B | 13.1 % / 12.8 % |
| app esp32s3-8mb-octal / -16mb-octal | 1,703,648 B | - | - |
| loader esp32 / esp32s3 | 678,032 B / 687,152 B | 786,432 B | 86.2 % / 87.4 % |
| web files (all variants) | 311,615 B | 720,896 B (4 MB) | 43.2 % |

CI gates: app <= 90 % of `app0`, loader <= 90 % of its slot, web files <= 85 % of `littlefs`.

Assets per variant and tag: `xzg-<variant>-<tag>.bin` (app), `-fs.bin` (LittleFS), `-boot.bin`, `-ptable.bin`,
`-full.bin`. `flash.json` lists every file with its offset for a flash that keeps nvs and persist (write each file at
its offset, skip otadata). `-full.bin` at 0x0 **erases nvs and persist** (clean install, wipes settings and Zigbee data).

## 7. PSRAM detection

One image per chip and flash size works with and without PSRAM: `CONFIG_SPIRAM=y` with
`CONFIG_SPIRAM_IGNORE_NOTFOUND=y` in every variant; the chip is probed at start.

| | ESP32 | ESP32-S3 (plain images) | ESP32-S3 (`-octal`) |
|---|---|---|---|
| Mode | `SPIRAM_TYPE_AUTO` (run time) | quad, compile time | octal, compile time (`sdkconfig.defaults.s3octal`) |
| Speed | 40 MHz | 80 MHz | 80 MHz |
| No PSRAM found | starts without | starts without | starts without |
| Measured | 8 MB chip -> 4 MB heap (board limit, see below) | 2 MB chip -> 2048 KB heap | none |

- **ESP32 maps at most 4 MB of external RAM.** An 8 MB chip therefore shows `espPsram` 8 and `espPsramHeapSize`
  4096 KB; the rest is reachable only through the himem bank API, which is not used. The web shows "8 MB, 4 MB usable".
- **S3 quad or octal cannot be detected at run time by ESP-IDF 6.1.1** (different source files and timing tables). An
  octal module with a quad image should run without PSRAM; this is not proven (no board). The eFuse `PSRAM_CAP` tells
  the in-package size, so the UI can say "PSRAM present, not usable with this image" (`espPsramPkg`).
- What goes to PSRAM when there is some: cJSON, mbedTLS (plain `malloc`), any other `malloc()` above 512 B. Task
  stacks and DMA buffers stay internal. Numbers: [HEAP_ANALYSIS.md](HEAP_ANALYSIS.md).
- Loader and bridge do not use PSRAM.
- A physical chip size for the classic ESP32 is not exposed (not obtainable at run time in a reliable way); only the usable size is reported.

## 8. Device limits

`maxDevices` is decided at start from the memory and the `persist` size of this board (`zigbee_auto_max_devices()`,
main/zigbee_glue.c). The effective limit is the minimum of the Zigbee setting `zbMaxDev` (default 150, 1..400), the
compile-time bound of the component (400, as `SPIRAM` is compiled in) and:

| PSRAM heap at start | RAM limit | | `persist` size | Flash limit |
|---|---|---|---|---|
| none | 24 | | 256 KB (4 MB) | 48 |
| under 1 MB | 48 | | 512 KB (8 MB) | 99 |
| under 3 MB | 200 | | 1 MB (16 MB) | 201 |
| 3 MB and more | 400 | | | |

Flash limit = (bytes - 16 KB reserve) / 5 KB per device, at least 8. Result: 24 devices without PSRAM on 4/8/16 MB;
with PSRAM on 4 MB flash: 48.

- Saved records above the limit **stay on the flash** and are reported as `skipped`; raising the limit brings them back.
- Without PSRAM 24 saved devices leave 63 KB of internal heap at the lowest point (component v0.5.6, measured on the
  ESP32 4 MB board). With v0.5.5 and 24 cloned records the heap collapsed and the board rebooted; that was fixed by the
  attribute cache in v0.5.6 and the limit of 24.
- Capacity of `persist` (measured with the 16 KB reserve): records of 1-2.1 KB take 4.4 KB each, 54 fit in 256 KB, 113 in 512 KB, 232 in 1 MB.
  A record above 4 KB takes two blocks (27 / 58 / 120). The limit above budgets 5 KB per device. The description cache (about 40 KB) shares
  the partition. Table: [TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md](TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md).
- Component numbers (docs/memory.md there): v0.5.0 without PSRAM: 12 devices 98 KB free, 24: 79 KB, 31: 66 KB.
