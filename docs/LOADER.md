# Loader

Permanent small firmware in the partition `loader` (factory slot, 0xC0000 bytes). It installs the app and, when needed, the web files.
Source: `tools/bridge` with `XZG_PROFILE=loader`. Contract with the app: [PARTITIONS.md](PARTITIONS.md), `main/ldr_proto.h`.

- Build: `tools/bridge/build_loader.sh esp32` or `esp32s3` -> `tools/bridge/build-loader-<chip>/xzg_loader.bin`. One binary per chip for
  every flash size (it reads the installed table) and with or without PSRAM (it does not use PSRAM).
- Size gate: 90 % of the slot = 707788 B. Local build of 2026-12-24 (c3ff084): ESP32 681472 B (86.7 % of the slot), ESP32-S3 688736 B (87.6 %).
- Network: Ethernet (ESP32: internal EMAC, LAN8720 driver or the generic PHY driver; ESP32-S3: W5500) and Wi-Fi client with the settings
  of the app (NVS `storage`), 2.4 GHz only. No address after 60 s: open access point `XZG-LOADER-XXXX`, http://192.168.4.1.

## What it does at start
| Situation | Action |
|---|---|
| no command, app and web files complete | starts the app |
| no command, app or web files missing | page |
| op 1, 3, 6 | downloads app, web files, or both. After a reset: see "One start per command" |
| op 2, 4 | page, waits 10 minutes for an upload, then starts the old app if it is still complete |
| op 7, or a new app that crashed before it confirmed itself | installs the last good release, once. If none is known, or app0 already holds exactly this release: page, see "Page after a crash loop" |
| new app that was reset without a crash before it confirmed itself | starts it again, at most twice, then as above |
| any command, but `app0` holds another valid app than the one that wrote it (USB flash) | reports "command dropped", starts the app |
| unknown operation or newer protocol | reports "not supported", starts the app |
| the loader itself crashed 3 times in a row | page, the command is not run |

A command is finished when `state` is OK or FAILED; the keys stay until the app has reported them.

### One start per command
The loader marks a command as taken (`state` RUNNING) at its first start. If it starts again with the same command (reset, power cycle, USB
flash):

| `app0` and web files | op 1-4 | op 6 (bridge) | op 7 (crash loop) |
|---|---|---|---|
| complete | command dropped, app starts, reports `failed`: "the loader was restarted, command dropped" | goes on, without the parts in `done` | goes on |
| not complete (cut upload or download) | goes on | goes on | goes on |
| `app0` holds another build than the one that wrote the command | dropped, app starts | the bridge writes no `from`: goes on | dropped, app starts |

So the loader page stays only when there is no complete firmware, after a crash loop, or after a new request. Saving Wi-Fi settings on the page
restarts the loader and keeps the command. Before a USB flash of a board whose migration (op 6) is not finished: erase `nvs`, or let it finish.

### USB flash and otadata
`idf.py flash` writes a blank `otadata`: the bootloader starts the loader, which finds no command, verifies `app0` and starts it. Writing only
`app0` (`app-flash`, esptool at 0x10000) works too: `otadata` then points to `app0` or is blank. No otadata reset is needed.
After a crash loop flash another build: the same build stays on the crash loop page (*Start anyway* there, or `POST /boot`).

## When a download fails
1. Three attempts (after 5 and 30 s). A file with another size or SHA-256 than announced, or
   for another device, is not asked for again.
2. The old app is still complete (nothing was written yet): it is started and reports the error.
3. Otherwise in turn: the current release (`manifest.json` in the directory of the file), the last good release, the command again.
   Pauses grow to 10 minutes. The page stays usable, an upload ends the loop.

## Writing
- Targets are found by label and subtype: `app0` (ota_0) and `littlefs` (0x83). `persist`, `nvs` data of the app and `certs` are not written
  (exceptions: the NVS namespace `ldr`, and `storage/network-config` when Wi-Fi is set on the page).
- Checks before the erase: app = chip, project name, size; web files = LittleFS image of exactly the partition size.
- The head of an image (first 4 KB of the app, superblock pair of the web files) is written last, after the SHA-256 of the rest was right.
  A power cut or a wrong hash leaves nothing that starts.
- Plain http only for files whose SHA-256 came with the command. https uses the roots in `certs`; without them https is refused.

## Page and HTTP API
| Request | Effect |
|---|---|
| `GET /status` | JSON, see PARTITIONS.md |
| `POST /upload` | body = app `.bin` |
| `POST /upload?t=fs` | body = web files image `-fs.bin` |
| `POST /retry` | the pending command again, else the last good release |
| `POST /last`, `POST /latest` | last good release; newest release (app + web files) |
| `POST /boot` | starts the app, even without web files |
| `POST /wifi` | `{"wifiSsid","wifiPass","ethEnbl"?}`, saves and restarts |

### Page after a crash loop
The app records every build that ran for 10 minutes: version, size and SHA-256 of the `.bin` file (`good_*` in NVS), also when it came over
USB or through the page and is no release. **There is no copy of the image, on any flash size** (one app slot): the loader can download a
release again, a build that is no release has to be uploaded by the owner. Keep the `.bin` files you flash.

| Known | Page says |
|---|---|
| last good build | *The last good build is `20261223 (bdbfc43)`, SHA-256 `...`. The device keeps no copy of it: upload its .bin file again.* Compare with `shasum -a 256 file.bin` |
| the crashing build is the last good build itself | *upload another firmware or install the latest release* |
| none (no build ran for 10 minutes yet, or NVS erased) | *no good build is known* |

With a last good release on record the button *Install last good release* is there as well. If that release is another build than the one
in `app0`, the loader has installed it by itself before (once), even when a USB build was good later: a running older release is better than a
page. `GET /status`: `good` (version, "" = unknown), `gsha` (64 hex), `grel` (1 = it is the last good release), `gsame` (1 = it is what
`app0` holds), `crash` (1 = the page is up because the app crashes).

Answers: 200, 401 token missing or wrong, 409 busy, 500 with the error text. With `tok` in NVS every POST needs `X-Ldr-Token`; the page
takes it from the address (`http://<ip>/#<token>`) or from `sessionStorage.ldr`. Switching the power off and on removes the token, so a lost
page never locks the owner out. Without a token the page is open to the LAN (owner decision).

## Tests
- Host: `tools/bridge/test/run.sh` (`test_loader_logic.c`: decisions, token, URLs, manifest; `test_loader_install.c`: installs on an
  emulated flash with all three tables, power cuts, nothing outside the target changes).
- Hardware: `tools/bridge/test/hw/handoff_hw.py` (keeps the settings): restart into the loader only on request, one start per command, USB flash.
- Test releases: the manifest `tag` must equal the app's own `XZG_RELEASE_TAG` (build with `XZG_VERSION_DATE=XZG_RELEASE_TAG=<tag>`), otherwise the app finds no manifest for itself and never updates the loader/certs; the loader is written once per commit (`ptRev`), so a second test release needs another commit.
- Hardware: `tools/bridge/test/hw/loader_hw.py` (erases the settings of the board). `nightly` needs a loader built with
  `XZG_RELEASE_BASE=http://...`: a release build refuses a manifest over plain http.

Results 2026-12-23 on .87 (ESP32, 4 MB, LAN8720) and .80 (ESP32-S3, 8 MB, W5500), all passed on both (summary table in
[TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md](TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md); overview: [STORAGE_AND_UPDATES.md](STORAGE_AND_UPDATES.md)):
- upload of web files and app, wrong files refused; op 1, 2 (token), 3, 6 (reset during the web files), 7
- faults: 404, other size, flipped byte, replaced file, connection cut, app that panics after 10 s -> last good release
- `persist` filled with random bytes and compared over USB after upload and op 6: unchanged
- https from GitHub with redirect; .80 also with the 4 MB table (upload, op 6)
- Wi-Fi client (open network, the access point of the other board's loader) and access point
- 16 MB table: all 13 tests of `loader_hw.py` that need no Wi-Fi client, on the Sonoff Dongle-M (ESP32, IP101)

Not tested: Wi-Fi with a password (the test network is 5 GHz only, reason 201 = not found), RTL8201, a board with octal
PSRAM, a power cut (only resets over USB).
