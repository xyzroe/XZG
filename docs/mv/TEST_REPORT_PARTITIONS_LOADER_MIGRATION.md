# Test report: partitions, `persist` partition, loader, update through the loader, migration bridge

> Archived 2026-12-26. The partition layout, loader and bridge design are the same as tested here. Added later:
> `persist` of 2/4 MB on 8/16 MB boards (#31), app and web files in one loader run (#248), web login kept by the
> bridge (#255), single-core `esp32-4mb-solo` variant (#259). Those changes are not covered by this report.

All hardware tests of 2026-12-23 on branch `feat/persist-loader`, unless stated otherwise. What is designed and how:
[STORAGE_AND_UPDATES.md](../STORAGE_AND_UPDATES.md). Test definitions T1-T11 come from the plan of the program; the results
here are what was actually run. **Anything not listed as passed is in the NOT TESTED list at the end.**

## Boards and builds

Generic names; the bench table is in the test bench notes (not in this repository).

| Name | Board | Flash / PSRAM | Network | Coordinator | Used for |
|---|---|---|---|---|---|
| **ESP32-4M** | ESP32-D0WD-V3 (Olimex-style, Olizig) | 4 MB / none | LAN8720 Ethernet, Wi-Fi | CC2652 (Z-Stack) | persist, loader, app update, bridge; the only board with USB |
| **S3-8M** | ESP32-S3 (ESP Thread Border Router board) | 8 MB / 2 MB quad | W5500 Ethernet, Wi-Fi | ESP32-H2 (ZBOSS, local UART) | persist, loader (8 MB and 4 MB table), app update |
| **ESP32-16M-EZSP** | ESP32-D0WDR2-V3 (Sonoff Dongle-M / Dongle Max MG24) | 16 MB / 2 MB in the package | IP101 Ethernet, Wi-Fi | EFR32MG24, EmberZNet 7.4.5, EZSP v13, 115200 baud | `esp32-16mb`, loader, EZSP; section 8 |
| **ESP32-16M** | ESP32 (LilyGO T-ETH-Lite) | 16 MB / 8 MB quad (4 MB mapped) | RTL8201, network only | none | PSRAM measurement, bridge over the network; never flashed over USB (no BOOT/RESET, no UART) |

Builds: local test builds of the branch (`nightly-...`, partly `-dirty`) for the loader and the app, served by a release
server in the LAN (plain http); CI builds for sizes. Releases for the update tests were built with a test switch that
makes the app abort: `.1`/`.2` = no crash, `.3` = abort 10 s after start, `.4` = abort 45 s after start, `.5` = no crash.
Host: macOS, serial log over USB, test scripts under `tools/bridge/test/hw/`. "Reset" = EN/RTS, which stops the chip like a
power loss; there was no real power cut.

## 1. `persist` partition (T1-T3)

| # | Test | Board | Method | Result |
|---|---|---|---|---|
| T1 | USB clean install of the new table, boots, network, Zigbee up | ESP32-4M (`esp32-4mb`), S3-8M (`esp32s3-8mb`) | USB flash; serial log; `/partinfo`; `GET /api?action=1&param=root` | **PASS** both. S3-8M repeated with raw output, see below (blank `persist` is formatted once) |
| T2 | Regression of the lost battery device: update app + FS over the air, then flash `littlefs` over USB; sensor stays listed | - | - | **not tested with a real sensor. Owner to verify: pair a battery sensor, update app + FS, the sensor stays listed** (also after a USB flash of `littlefs`). The storage part is covered by T3 |
| T3 | `persist` survives a USB flash of `littlefs` only, and an app + web FS update | ESP32-4M, S3-8M | S3-8M: MD5 of the partition computed by the chip before and after the flash; the network comes back | **PASS**, raw output below; app + web FS update: loader tests, "flash verified: littlefs, persist" after upload and op 6 on both boards |
| corrupt `persist` | `persist` is not blank and not a valid LittleFS: must not be formatted | S3-8M | 512 KB of random bytes written, boot, MD5 afterwards | **PASS**: not formatted, content unchanged, Zigbee runs on the web FS, no reboot loop; raw output below |
| boot cap | 24 and 30 saved device records without PSRAM | ESP32-4M | synthetic records in `/persist/zb/dev`, then boot; v0.5.5 vs v0.5.6 | old firmware (v0.5.5): **24 records -> heap collapse and reboot**. Fixed (component v0.5.6 + device limit): 24 devices, lowest free heap 63-83 KB, web OK; with 30 saved records 6 are `skipped` at the limit of 24 |
| fill | how many device records fit in `persist` | host + S3-8M | LittleFS image filled on the host with the block size and the 16 KB reserve of the firmware; the full 512 KB image booted on S3-8M | **measured**, table below: 54 records of 2.1 KB in 256 KB, 113 in 512 KB. S3-8M with the full image: 99 devices loaded (the limit), 14 left on the flash, Zigbee up, web OK |

### Raw output of T1, T3, corrupt and full `persist`

S3-8M, CI build `20261223 (cddcf70)` of run 51285384874, 2026-12-23 09:30-09:36. The status lines are fields of `GET /api?action=1&param=root`.

```text
# 1 persist erased (blank), bootloader + table + app + web files flashed
I (809) persist: partition is blank, formatting (first use)
I (819) persist: mounted: 512 KB, used 8 KB
persistState ok, persistUsed 48, zbState up, zbAdapter zboss, zbCh 11, zbPan 779b, fsStale false
# 2 only littlefs flashed over USB, MD5 of 0x670000 + 0x80000 computed by the chip
persist before c4c3b989e0d34158c8e0dae1cd795183
persist after  c4c3b989e0d34158c8e0dae1cd795183 SAME
I (809) persist: mounted: 512 KB, used 48 KB
persistState ok, zbState up, zbCh 11, zbPan 779b
# 3 full image with 113 records
I (869) persist: mounted: 512 KB, used 500 KB
W (8639) zb_lib: /persist/zb/lib/root.json not cached: filesystem full
persistState ok, persistUsed 508, zbState up, zbDev 99
# 4 random bytes, MD5 ac606570cfe86dce447e8a9405c3f98f
E (809) persist: mount failed (ESP_FAIL), NOT formatted; Zigbee runs on the web FS until persist is fixed
persistState corrupt, zbState up; MD5 after 50 s of running: ac606570cfe86dce447e8a9405c3f98f
# 5 persist erased again
I (809) persist: partition is blank, formatting (first use)
persistState ok, zbState up
```

### Capacity of `persist`

Synthetic records, saved as the firmware does it (`.tmp`, rename) until less than 16 KB would stay free. A clone of a real record is about 2.1 KB.

| Record size | 256 KB (4 MB flash) | 512 KB (8 MB) | 1 MB (16 MB) | Flash per record |
|---|---|---|---|---|
| 0.4 KB (stored inline) | 71 | 151 | 311 | 3.2-3.4 KB |
| 1 - 2.1 KB (one block) | **54** | **113** | **232** | 4.3-4.4 KB |
| 4.2 KB (two blocks) | 27 | 58 | 120 | 8.4-8.9 KB |
| device limit of the firmware (5 KB per device) | 48 | 99 | 201 | |

The limit of the firmware fits for records up to 4 KB. If most records were larger, a save would be refused ("not saved: filesystem full",
the previous record stays) before the limit is reached. The cache of device descriptions (about 40 KB after the first start) shares the
partition: with it about 45 records of 2.1 KB fit in 256 KB. Without PSRAM the RAM limit of 24 comes first.

Component host test for the atomic save (`test_atomic`, 83 checks, cut at every step): see section 6.

## 2. Loader (WP2 list, T7)

Script `tools/bridge/test/hw/loader_hw.py`, release server in the LAN over plain http. **All rows PASS on ESP32-4M and
S3-8M** unless marked.

| # | Test | What was checked | Result |
|---|---|---|---|
| L1 | upload: empty board | page; status fields; web FS of another size refused; web FS as firmware refused; firmware as web FS refused; web FS upload 5.6 s / 4.6 s (ESP32 / S3); firmware upload 15.1 s / 13.5 s; persist unchanged | PASS |
| L2 | token: op 2 with a token, started by the app | `auth=1`; 401 on /upload, /upload?t=fs, /boot, /retry, /last, /latest, /wifi without it; both uploads with token; result ok | PASS |
| L3 | op 6: app + web files, reset during the web files | result ok; app not downloaded again (`done` bits) | PASS |
| L4 | op 3: web files only | result ok; app not touched | PASS |
| L5 | op 1, server answers 404 | the untouched old app comes back and knows why | PASS |
| L6 | op 1, another file size than announced | refused before the erase; app reports the failure | PASS |
| L7 | op 1, flipped byte (no manifest) | SHA-256 mismatch; last good release; app reports both | PASS |
| L8 | op 1, file replaced on the server (nightly) | current release next to it; a file with another SHA-256 is not started | PASS |
| L9 | op 1, connection cut half way, server fine again | second attempt | PASS |
| L10 | op 7: last good release by itself | installed once; identical app in app0: page only, *Start anyway* works | PASS |
| L11 | new app panics 10 s after start, before it confirms itself | last good release installed | PASS |
| L12 | https from GitHub with the roots in `certs` | TLS and the redirect work; a firmware for another device is refused before the erase | PASS |
| L13 | S3-8M with the **4 MB table** | upload, op 6 | PASS |
| L14 | Wi-Fi client: Ethernet off | against the access point of the other board's loader | PASS |
| L15 | access point | no address after 60 s -> `XZG-LOADER-XXXX`, 192.168.4.1 | PASS |
| - | Wi-Fi client with a password | the only test network is 5 GHz (channel 64): ESP32 cannot join it (reason 201 = not found) | **not tested** |
| T7 | S3 loader on W5500 and Wi-Fi; `esp32s3-4mb` | loader: PASS (W5500, Wi-Fi client/AP, 4 MB table). The `esp32s3-4mb` **app** image: not flashed | partly |

`persist` filled with random bytes and compared over USB after upload and op 6: unchanged on both boards.

### Handoff only on request, for one start

2026-12-24, `tools/bridge/test/hw/handoff_hw.py`, app and loader c3ff084 (the boards show 17220f6, its hash before a rebase), settings kept (H7: the same code before a rebase). The other build is f6ef2ab. Resets over USB, not a real power cut.

| # | Test | ESP32-4M | S3-8M |
|---|---|---|---|
| H0 | before the fix (f6ef2ab): POST without a header; then USB flash of `app0` | loader; **loader again**, op 2 still pending | not run |
| H1 | POST without `X-Confirm`, wrong value, own page without it, foreign `Origin`, `null`, too long: 403; GET: web page. No restart | PASS | PASS |
| H2 | POST with `X-Confirm` (script; `Origin` of the device) | loader, op 2, token | loader, op 2, token |
| H3 | reset while the loader waits | app, `failed`, "the loader was restarted, command dropped" | same |
| H4 | USB flash of only `app0` while the loader waits: other build, new build, same build | app, 3 of 3 | app, 3 of 3 |
| H5 | USB flash of only `app0` while the app runs; app + web files + loader + blank `otadata` | app | app |
| H6 | upload cut half way, reset | loader waits (no valid app); upload again, app, result ok; next reset: app | same |
| H7 | crash loop (build that aborts after 35 s, 5 crashes in 190 s), op 7, then USB flash of `app0` with a good build | app (`replaced 1`), also after another reset | not run |

Not run: the button in a browser (the request with the same headers is H2); op 1 and 3 cut by a reset (host test).

## 3. App update through the loader (T4-T6)

Serial logs of ESP32-4M (03:09-03:47) and S3-8M (03:58-04:16), releases from the LAN server.

| # | Test | ESP32-4M | S3-8M | Evidence (serial log) |
|---|---|---|---|---|
| T4a | normal update (op 1) | PASS | PASS | `ldr: handoff op=1` -> `loader: downloading (attempt 1)` -> `loader: installed` (35 s / 20 s) -> app: `result: ok err=0 tries=1` -> `fwu: confirmed` |
| T4b | flipped byte in the app file, 6 attempts | PASS | - | `SHA-256 mismatch` (4 logged; `tries=6` reported) with "current release" and "last good release (attempt 3/6)" in turn -> `last good release installed` -> app: `failed err=265 tries=6 ... last good release installed` |
| T4c | reset during the download | - | PASS | `interrupted at 573440` -> `downloading (attempt 2)` -> `installed` |
| T4d | network/server failure (404, connection cut) | PASS (loader tests L5, L9) | PASS (L5, L9) | old app comes back and reports the error |
| T5a | new app aborts 10 s after start (release .3), before it confirms itself | PASS | PASS | bootloader starts the loader (`aborted 1 crash 1/0`) -> `last good release installed` -> app runs |
| T5b | confirmed app crash-loops (release .4: abort 45 s after start) | PASS | PASS | `crash reset 1 of 5` ... `5 of 5` -> `handoff op=7` -> `loader: op 7` -> last good release installed; app: `the firmware kept crashing, the last good release is back` |
| T6a | loader update from the app | PASS | PASS | `fwu: writing the loader` -> `loader ... written` (pass 1 + pass 2) |
| T6b | reset in the middle of the loader write | PASS (power-on reset 6 s after "writing the loader") | PASS (USB reset 7 s after) | app boots, `the loader image is damaged`, writes the loader again -> OK |
| T6c | damaged loader in flash | PASS | PASS | `handoff failed: ESP_ERR_OTA_VALIDATE_FAILED`, the app refuses the update until the loader is rewritten |
| T6d | certs update | - | PASS | `ldr: certs copy 0 seq 1: ESP_OK` |
| U | manual upload of an app through the loader page (op 2, token) | - | PASS | `app upload refused` (409) -> `handoff op=2` -> `loader: waiting for upload` -> `firmware installed` |

### Last good release only after 10 minutes

ESP32-4M, 2026-12-23 09:37-10:24, releases of the branch with the real 600 s rule from the LAN server. `.11` and `.14` are stable, `.12` aborts
50 s after the start (confirmed at 33 s), `.13` aborts 70 s after the start. Host test of the rule: `tools/test/fwupdate_logic_test.c`.

| Step | Result |
|---|---|
| A: `.11` over USB, no last good release in NVS (`last 0`); runs 11 minutes | stored as last good (the loader reports `last 1`), **PASS** |
| B: update to `.12` | confirmed after 33 s, 5 crash resets, op 7, `.11` installed again: the crashing build did not replace the record, **PASS** |
| C: update to `.13` | the record stays `.11` after 5 crashes (*last good release* in the loader installs `.11`), **PASS**. But no automatic recovery: every start lives longer than 60 s, so the crash counter stays at "1 of 5" |
| D: update to `.14`, runs over 10 minutes | `last good release: .../20261223.14/...` logged, 603 s after the start, **PASS** |
| E: update to `.12` again | 5 crash resets, op 7, `.14` installed: the record had moved to `.14`, **PASS** |

```text
B  W ldr: loader ... result: ok err=0 tries=1 ... installed        <- .12
   I (32869) fwu: confirmed: ESP_OK
   W ldr: crash reset 1 of 5 ... 5 of 5 (one per 57 s)
   W ldr: handoff op=7
   loader: last good release (attempt 1) / last good release installed   (server: GET .../20261223.11/xzg-esp32-4mb-20261223.11.bin)
   E fwu: the firmware kept crashing, the last good release is back
C  W ldr: crash reset 1 of 5   (5 times, one per 78 s)
D  I (32842) fwu: confirmed: ESP_OK
   I (602852) ldr: last good release: http://<host-ip>:8123/download/20261223.14/xzg-esp32-4mb-20261223.14.bin
E  W ldr: crash reset 1 of 5 ... 5 of 5, handoff op=7, last good release installed   (server: GET .../20261223.14/...)
```

Step C showed a gap: a build that crashed later than 60 s but before 10 minutes restarted for ever. Closed, next section.

### Crash at any time before 10 minutes

ESP32-4M, 2026-12-23 11:28-11:55. The counter is now in NVS and is cleared by 10 minutes of uptime only
(STORAGE_AND_UPDATES.md, 3.7). `.21` = stable, over USB, last good after 10 minutes. `.22` = same code, aborts 120 s after the start.

| Step | Result |
|---|---|
| update `.21` -> `.22` | installed, confirmed after 33 s |
| 5 crashes, one per 127 s, with an EN reset (power-on reset) 60 s after the second | `crash reset 1 of 5` ... `5 of 5`, the reset did not clear the counter, **PASS** |
| fifth crash | op 7, `.21` downloaded and started 23 s later, app reports the reason, local Zigbee up again, **PASS** |

```text
11:44:36 W ldr: crash reset 1 of 5
11:46:44 W ldr: crash reset 2 of 5
11:47:44 rst:0x1 (POWERON_RESET)
11:49:53 W ldr: crash reset 3 of 5
11:52:01 W ldr: crash reset 4 of 5
11:54:09 W ldr: crash reset 5 of 5
11:54:09 W ldr: handoff op=7
11:54:13 loader: last good release (attempt 1)
11:54:29 loader: last good release installed   (server: GET .../20261223.21/xzg-esp32-4mb-20261223.21.bin)
11:54:35 E fwu: the firmware kept crashing, the last good release is back
```

Host test (`ldr_logic_test`): crash after 1 s to 599 s gives up on the fifth crash, 600 s and later never. Not run on hardware: the clearing of
a counter above 0 after 10 minutes; a crash loop of the last good release itself (the loader then stays on its page).

### Build flashed over USB: no release, crash loop

2026-12-23 18:41-19:16, local builds of bdbfc43, no release record in NVS (`last 0`), real 600 s rule. Good build = the commit, crashing build =
the same code that aborts 120 s after the start. Both flashed over USB. There is no copy of the image on any flash size (one app slot): the owner uploads the file.

| Step | ESP32-4M | ESP32-16M-EZSP |
|---|---|---|
| Crashing build, no good build known | not run | PASS: 5 crash resets, op 7, page *no good build is known*; upload of the good build starts it |
| Good build runs 10 minutes | PASS: `last good build: 20261223 (bdbfc43)` logged after 604 s, SHA-256 equal to that of the file | PASS, after 605 s (this build came through the loader page) |
| Crashing build over USB, app only | PASS: 5 crash resets, one per 124 s, op 7, page; `good`, `gsha` = the good build, `crash` 1 | PASS, same |
| Page | PASS: names the build and asks for its file, English and Russian; no *last good release* button | status only |
| Upload of the good build on the page | PASS: starts, state valid; the app reports *the firmware kept crashing, another one was installed* | PASS, same |

```text
18:52:51 I (603814) ldr: last good build: 20261223 (bdbfc43), 1738784 B, SHA-256 3d0a5d96...: ESP_OK
18:53:04 crashing build over USB
18:55:43 W ldr: crash reset 1 of 5 ... 19:03:57 5 of 5, handoff op=7
19:03:59 loader: the firmware keeps crashing: upload the last good build again
```

Host tests: `test_loader_logic` (text of the three cases). Not run on hardware: the last good build itself starts to crash (`gsame`), a USB build
with an older last good release on record (that release is installed, as before), ESP32-S3 (built only).

Not verified: an automatic install that is offered a second time (taken once), `updAutoCheck` timing, MQTT update entity.

## 4. Migration bridge (T8, T10)

Script `tools/bridge/test/hw/hw.py` on ESP32-4M (old firmware 20240914 and 20261115), release server in the LAN over
plain http. PASS = new app runs, all 12 test settings (time zone, NTP, socket port, MQTT) kept. Raw logs were in the
work directory of the run (`hw/<case>.log`); the review changes (commit 4de44fd) were checked on hardware again (R3).

| # | Case | Old firmware | Result |
|---|---|---|---|
| T8 | Full run, bridge in app1 | 20240914, 20261115 | PASS, PASS |
| T8 | Full run, bridge in app0 (old firmware updated once before) | 20240914, 20261115 | PASS, PASS |
| T10 | Reset in the countdown | 20261115 | starts again with countdown, PASS |
| T10 | Reset during the self-copy (app1 -> app0) | 20240914 | PASS |
| T10 | Reset during the loader download, three times | 20261115 | PASS |
| T10 | Same, once, bridge in app0 | 20240914 | PASS |
| T10 | Reset after the old settings were erased; just before the last step; just after it | both | PASS (3 runs) |
| T10 | Reset while the loader installs the app, twice | 20261115 | PASS |
| T10 | Reset 0.05, 0.25, 0.45 s after "caches off" (bootloader write) | both | **does not start, USB needed** (3 of 3) - the known fatal window |
| T10 | Reset at 0.53, 0.60, 0.65 s (table done, otadata, end) | both | new firmware starts (3 of 3) |
| T10 | After a cut at 0.25 s: old firmware flashed over USB, NVS and journal kept, migrated again | both | countdown and new import, PASS |

- Length of the last step: bootloader 449-504 ms, table 47-67 ms, otadata 88-128 ms. Fatal window: the two writes
  together, 0.52-0.57 s (measured). No reset hit the table write itself; by design it is fatal too.
- `otadata` as the old firmware leaves it: VALID, UNDEFINED, and NEW (20261115 after its own update): all handled.
- Status: T8 4/4, T10 all cases. T9 (16 MB): not from the table of the old XZG, but from an older IDF table, see below.
- Host simulation (`test_bridge_flash.c`): power cut inside every erase, page program and NVS write for 4, 8 and 16 MB,
  bridge in app0 and app1. Example from CI: "16 MB, write protected above 4 MB, bridge in app1 -> 4 MB layout: 82 cuts,
  14 in the finisher, 13 need USB (bootloader/table only), 0 back in the old firmware"; "old firmware flashed back
  after a cut: 376 of 376 start fresh with countdown and import". The bootloader in the simulation is a model.

### Older IDF tables to the new layout (2026-12-23)

Script `tools/bridge/test/hw/hw_idf.py`. ESP32-16M-EZSP got the build of 2026-12-22 (4fa1d3a, 8 MB table `partitions_8mb_esp32_zb.csv` on the 16 MB chip, as on
ESP32-16M) over USB; the bridge went through `POST /update` of that build. PASS = new app runs from the 16 MB layout, `persist` ok, Ethernet and Zigbee up on
the same channel and PAN, settings unchanged.

| Case | Result |
|---|---|
| Dry run (nothing written, old firmware back) | PASS (2 runs) |
| Full run, bridge in app1 (copies itself to app0) | PASS (3 runs), 110 s from the upload to the new app |
| Full run, bridge in app0 | PASS (3 runs) |
| Reset in the countdown | old firmware starts again (rollback), PASS |
| No network (bridge built without Ethernet, deadline shortened to 100 s) | old firmware starts again, PASS |
| Release server without a manifest | old firmware after 3 tries, PASS |
| Reset during the self-copy; loader download three times; the same once in app0; certs download | PASS (4 runs) |
| Reset just before the last step; just after it | PASS (2 runs) |
| Reset 0.23 s after "caches off" (table done, otadata) | bridge starts under the new table and continues, PASS |
| Reset 0.02 s after "caches off" (bootloader) | **does not start, USB needed**: the known fatal window |
| Reset 0.16 s after "caches off" (table) | **does not start, USB needed**: same |
| Reset while the loader installs the app, twice | PASS |
| ESP32-4M, 4 MB table with one slot (`partitions_4mb_zb.csv`), bridge written over USB: full run; reset twice during the loader download; reset just before the last step | PASS (3 runs) |

- Last step from an IDF bootloader: bootloader 136-143 ms (2 of 7 sectors differ), table 62-65 ms, otadata 116-127 ms. Fatal: the first two, 0.20 s.
- GPIO12 driven high during the software reset at the end of the last step: strapping value in the ROM log unchanged (0x12), so the flash voltage strap is not read again.

**ESP32-16M (network only), 2026-12-24: migrated.** Script `gate.py`, release 20261223.91 in the LAN, no serial log.

| Step | Result |
|---|---|
| Rehearsal on ESP32-16M-EZSP: gate never opened; wrong PHY expected; mismatch in the countdown; real run | old firmware back (3 of 3); PASS |
| Dry run | PASS: 8 MB zb table recognised, flash 16 MB, RTL8201 up, 2 bootloader sectors differ, strapping 0x13, 331 NVS entries free, files verified, old firmware back |
| Old firmware to app1, both slots `valid` | PASS |
| Real run, bridge in app0 | PASS, 107 s from the upload to the new app |
| Afterwards | 16 MB layout, app0 `valid`, loader present, `persist` ok, Ethernet 100 Mbps, Z-Stack up on the same channel and PAN, no core dump |

Not done there: a power cycle, a later start of the loader by hand.

## 5. Heap, PSRAM, device limits (T11)

Measured 2026-12-23, read only (`GET /api?action=1&param=root`), firmware of 2026-12-22:

| Board | `espPsram` (MB) | PSRAM heap size / free / largest block (KB) | Verdict |
|---|---|---|---|
| ESP32-16M | 8 | 4096 / 4083 / 4032 | 8 MB chip, 4 MB mappable (ESP32 limit) |
| S3-8M | 2 | 2048 / 2009 / 1984 | complete (N8R2 module) |
| ESP32-4M | 0 | 0 | none fitted, boots normally |

- The S3 image no longer needs PSRAM (`SPIRAM_IGNORE_NOTFOUND`): it boots without PSRAM **by configuration only**; a run
  on an S3 board without PSRAM was **not tested** (no such board). The ESP32 image without PSRAM is ESP32-4M, in every test above.
- Internal heap at start on ESP32-4M (no PSRAM; `esp_psram: ... initialization failed. Bailing out`, then a normal start):
  web server up with 181 KB free; BLE proxy released 43 KB (182128 -> 225736 free). History and method:
  [HEAP.md](HEAP.md).
- Device limit without PSRAM: see section 1 (boot cap). Runtime rule: [STORAGE_AND_UPDATES.md](../STORAGE_AND_UPDATES.md), section 8.
- An S3 with octal PSRAM (`-octal` images) was never run (no board).

## 6. Host tests and CI

CI workflow `release.yml` (branch `feat/persist-loader`). Latest green run before the merge: **51289014479** on commit eb94bfb (also 51285384874 on cddcf70, 51279715007 on d5b8b51), all
jobs success: app esp32-4mb/-8mb/-16mb, esp32s3-4mb/-8mb/-16mb/-8mb-octal/-16mb-octal, loader esp32, loader esp32s3,
bridge esp32, host unit tests, release. Earlier green runs: 51242744952, 51249693311, 51268832186; three failures in
between (51272431001, 51273928864, 51276898194) were CI problems of the new host-test job, fixed by c1a2f23, e9f698e, 193356e.

| Job | What | Result |
|---|---|---|
| app <variant> | build; `tools/test/ptable_test.py` (IDF parser, rules, `xzg_parts.h`, binary table = CSV, S3 PSRAM mode = variant name, no octal flash) | PASS, 8 variants |
| loader <chip> | build, size gate 90 % of the slot | PASS |
| bridge esp32 | build (real run, payload = bootloaders + tables of 4/8/16 MB) | PASS |
| host unit tests | `ldr_logic_test` (decisions, token, URLs, crash counter), `fwupdate_logic_test` (backoff, 10 minute rule), `fwupdate_manifest_test` (schema 1 and 2, a real file); `tools/bridge/test/run.sh`: `test_bridge_flash`, `test_loader_logic`, `test_loader_install` (chip 0 and 9 = emulated ESP32 and S3), certs tests | PASS |
| release | assemble: manifest schema 2 (5526 bytes, limit 8192), size report and gate, artifacts (46 files) | PASS |

Size report of that run: app ESP32 1,731,488 B (77.7 % of the 4 MB slot), S3 1,700,048 B (76.3 %), S3 octal 1,703,648 B;
loader ESP32 678,032 B (86.2 %), S3 687,152 B (87.4 %); web files 311,615 B (43.2 % of the 4 MB slot).
Component host tests (separate repository): `test_atomic` (83 checks, v0.5.4); a mutant without the recovery fails 17 checks.

## 7. Bugs found on the way

| # | Bug | Fix |
|---|---|---|
| 1 | **Lost Zigbee device after an update.** Zigbee data was in the web file system; every FS update erased the whole partition (`esp_partition_erase_range(part, 0, part->size)`). Routers came back by themselves, the battery sensor only after a button press | `persist` partition (0x41), never written by an update; corrupt -> not formatted |
| 2 | A device record could be lost by a power cut in the middle of its save (`unlink` before `rename`) | component v0.5.4: `.tmp` + fsync + rename in one commit, recovery of a leftover `.tmp` (PR #24) |
| 3 | v0.5.4 did not build with `-Werror` (`format-truncation` in devdb.c) | v0.5.5 (PR #25) |
| 4 | 24 saved devices without PSRAM: heap collapse and reboot (attribute cache, about 350 B of cJSON per attribute) | v0.5.6 (PR #26) + device limit 24 without PSRAM |
| 5 | ZBOSS coordinator did not come up on S3-8M: the default UART baud was 115200 for every adapter; ZBOSS uses 460800 | a4895eb: default baud by adapter (ZBOSS 460800, others 115200), also for the boot detect; 2c45f74: the board starts its local coordinator by default |
| 6 | The loader took the *first* partition of subtype 0x83 as web FS: with `persist` in front of it, it would have erased the Zigbee data | by label and subtype (4392d7f) |
| 7 | Nothing called the handoff: with one app slot no update was possible | app hands over to the loader (f04199e) |
| 8 | A build became "last good" with its confirmation (30 s); one that crashed a minute later had nothing to go back to | last good only after 10 minutes (96572c9); tested on hardware, section 3 |
| 9 | The S3 image aborted at boot without PSRAM | `SPIRAM_IGNORE_NOTFOUND` for the S3 (5f6c93f) |
| 10 | Bridge (review of WP5): incomplete images could reach the last step, a restart loop instead of a page, manifest override in release builds, leftovers of an earlier run | 4de44fd, 233fbf7; all re-run on hardware (R3) |
| 11 | CI: host-test job failed (no lockfile for npm, missing OpenSSL headers, GCC false positives `-Wclobbered` in the setjmp harness, a leaked BIO in `test_certs`) | c1a2f23, e9f698e, d5b8b51, 193356e |
| 12 | A build that crashed between 60 s and 10 minutes after the start restarted for ever | crash counter in NVS, cleared by 10 minutes of uptime; section 3 |
| 13 | Picking the board in the list switched local Zigbee off (the profile was laid over defaults, UART mode 0) | the port modes of the user stay; ESP32-4M and S3-8M |
| 14 | **Devices lost:** local Zigbee switched on for a radio with a network on another channel than 11. The first start adopted it, the setting stayed 11, the second start took the difference for a wish to change the channel and formed a new network | component v0.5.7 / v0.6.0: the network of the radio (channel, PAN ID, extended PAN ID, key) always wins and the setting follows it; a new one only for an empty radio or after "Overwrite the network" |
| 15 | *Detect again* on ESP32-4M took LilyZig instead of Olizig, Ethernet stayed down. The two profiles are **not** the same pins: PHY power GPIO5 / GPIO12, button GPIO14 / GPIO34. After a warm restart the PHY was still powered through GPIO12 and answered the probe of the GPIO5 variant | all PHYs are switched off before the first probe; the board selected before wins when it is among the matches |
| 16 | **A new Sonoff Dongle-M ended in the loader.** Autodetect pulsed GPIO16 as the PHY power pin of other boards; on a chip with PSRAM it is the chip select of the PSRAM, the heap in it broke and the app crashed | boards that need a PSRAM pin are not probed and cannot be picked (400 with the reason); also covers GPIO17 on WROVER modules |
| 17 | EZSP v13: key of an adopted network not read (status and key are in another order than in v14). An emptied radio would have got the network back with a new key | component v0.6.1 (PR #29); same for v8-12 |
| 18 | Every answer of a radio on a local UART came up to 200 ms late; an EZSP radio needed 6 s from its reset to the network | component v0.6.1: 0.2 s. Z-Stack and ZBOSS start as before on ESP32-4M and S3-8M |
| 19 | Local mode with the baud on auto always used 115200 for EZSP; the Dongle-M was also seen with firmware at 921600 | the baud is measured at the start |
| 20 | A higher device limit was used at once without the memory limit, until the next restart | capped the same way as at the start |
| 21 | A bare `POST /app/boot?label=loader` (a probe, a page of another site) restarted the device into the loader | 403 without `X-Confirm: loader` or with a foreign `Origin`; H1, H2 |
| 22 | After a handoff every start of the loader waited 10 minutes for the upload again, also after a USB flash of the app: op 2 stayed pending in NVS (`otadata` was not the cause). After a crash loop a build flashed over USB was not started either, or was replaced by the last good release | a command counts for one start and only for the app that wrote it; H3-H7 |

Hardware results for 14 and 15 (2026-12-23, ESP32-4M with Z-Stack, S3-8M with ZBOSS):

| Check | ESP32-4M | S3-8M |
|---|---|---|
| Radio on another channel, setting 11, local mode on, then restart: network and setting | kept (ch 15 pan 472b), setting becomes 15; twice, from the UARTs and the Zigbee page | kept (ch 20 pan 1a2b) |
| Other channel saved without the confirmation | ignored | - |
| Overwrite with own channel, PAN ID, extended PAN ID, key | formed as entered | formed as entered |
| Own parameters entered, the radio has a network | radio network adopted | radio network adopted |
| Emptied radio (NIB deleted / "clear state") + own parameters | formed as entered | not tested |
| Cleared radio + saved network | restored: channel, PAN ID (key was not known: new one) | not tested |
| Wrong PAN ID, extended PAN ID, key | 400 with the reason | same |
| *Detect again* | Olizig every time, only the GPIO12 variant answers, Ethernet up | right board, Ethernet up |
| *Detect again*, no profile matches (`boards.json` without Olizig) | Olizig settings stay, status 3, Ethernet up | not tested |
| *Detect again*, only a profile without Ethernet matches | Olizig settings stay, status 2, Ethernet up | not tested |

EZSP: section 8.

## 8. `esp32-16mb` and EZSP: ESP32-16M-EZSP

2026-12-23, local builds, flash erased first. USB enters the bootloader by itself. Reading flash over USB works at 230400 baud, not at 460800.

### 16 MB table, PSRAM, loader

| Test | Result |
|---|---|
| Clean install (app, web files, loader, certs): table, first boot | PASS after bug 16: `app0` 0x10000 + 0xCA0000, loader 0xCB0000, `persist` 0xD70000 (1024 KB, formatted once), LittleFS 0xE70000, Ethernet up |
| PSRAM | 2048 KB found and usable, 2009 KB free at the lowest point without Zigbee |
| `loader_hw.py`, 13 tests: `upload token op6 fsurl offline size flip nightly cut recover crash https ap` | PASS, all 13 |
| `POST /app/boot?label=loader`, upload of web files (6.6 s) and app (14.4 s), back to the app; settings kept | PASS, several times; 401 without the token |
| App update from the LAN release server (op 1) | PASS, 27 s from the handoff to the new app |
| A confirmed build that aborts 120 s after the start (real 600 s rule) | PASS: `crash reset 1 of 5` ... `5 of 5`, op 7, loader page |
| The same with a last good release (test build: 90 s instead of 600 s, abort 40 s after the start) | PASS: the fifth crash, op 7, 20 s later the last good release is installed, Zigbee up, device online |
| `persist` after a USB flash of only `littlefs` (whole partition read, MD5) | PASS, `7a8e6de902283a50d1cfdb3b364cc925` before and after |
| Paired device after app + web files through the loader, USB flash of `littlefs`; also after erasing NVS, with the same content in `persist` | PASS, listed and reporting without a new pairing. It is a mains router, not a battery sensor |
| 231 saved device records (0.7 KB each) | 150 loaded with the default limit, 81 `skipped`; 200 with the setting 400 (PSRAM limit). 99 KB internal and 1716 KB PSRAM free at the lowest point, `/api/zigbee/devices` with 150 devices in 0.4 s |
| Wi-Fi | access point of the loader and scan in the app. Client: not tested (the test network is 5 GHz, the ESP32 has 2.4 GHz only) |

### Network parameters on EZSP

The values were compared with a separate script that reads the NCP through the TCP port (networkInit, getNetworkParameters, exportKey).

| Test | Result |
|---|---|
| Radio with the network of another firmware (ch 11 pan 6b92), local mode on | adopted. v0.6.0: key unknown (bug 17); v0.6.1: all four values as in the NCP |
| Local mode off and on, setting 11, radio on ch 20: twice | kept both times, the setting becomes 20 |
| Other channel saved without the confirmation | ignored |
| Wrong PAN ID, extended PAN ID, key | 400 with the reason |
| Overwrite with own ch 20, PAN 1a2b, extended PAN ID, key | formed as entered, the NCP agrees |
| Emptied radio, own parameters before the first start | formed as entered (ch 25 pan 2c3d) |
| Overwrite and emptied radio without parameters | new random network |
| Restart (EN reset) | resumed |
| Web page | current network read-only, key masked, shown and hidden with the button |
| Pairing | a real router (ZigUSB_C6) joined, interview, bindings and reporting done |
| Board picked in the list: profile 921600 baud, NCP at 115200, baud on auto | measured, 115200 used |

A build flashed over USB becomes the last good release only when the update check finds it as the latest release. Any other build is recorded by
version and SHA-256; a crash loop then ends on the loader page, which names it and asks for its file (section 3).

Not run on hardware: a saved network put back on an emptied EZSP radio; EZSP versions other than v13 (v8-12 key, v14+ status codes: host tests), an NCP at 460800 or 921600 baud, the radio firmware was not changed.

## 9. Larger `persist` (8 MB: 2 MB, 16 MB: 4 MB) - TEST PLAN, not run yet (2026-12-24, `feat/persist-2mb`)
Host/local (done, see the PR): `ptable_test.py` (tables, header, app0 >= 2 x app), `tools/bridge/test/run.sh` (new
fixtures `ptable_9fe0103_{8,16}mb.bin` classified as old tables, bridge plan without overlap), local builds esp32-8mb,
esp32-16mb, esp32s3-8mb with their table checked.
On boards (owner, after the OTA test on .80 is done; unpair the Zigbee devices first):
1. .80 (S3 8 MB, USB): clean USB install -> `/partinfo`: app0 0x420000, loader 0x430000, persist 0x4F0000 / 2 MB, `persistState` ok, Zigbee up.
2. .82 (ESP32 16 MB, USB): same, persist 0xA70000 / 4 MB.
3. .79 (16 MB, no USB) over the network with the bridge from the old loader table: settings kept, persist blank, loader page works, app update through the loader.
4. Power cut during the bridge before the finisher on a USB board (.82): the bridge resumes.
5. Capacity: fill `/persist/zbota` with 3 OTA images of 500 KB on 8 MB, store 100 device records; `persistUsed` matches.
6. .87 (4 MB): nothing changes, a normal update keeps the data.

## NOT TESTED (explicit)

Hardware
- `esp32s3-16mb` and `esp32-8mb` with the new table; `esp32s3-4mb` app image. Migration on 8 MB flash, and from the old XZG on 16 MB.
- EZSP on hardware: only v13 at 115200 baud (section 8).
- S3 with octal PSRAM (`-octal` images); an S3 board without PSRAM.
- T2 with a real battery sensor. **Owner to verify: pair a battery sensor, update app + FS, the sensor stays listed.**
- A real power cut (only resets over USB/RTS).
- Wi-Fi with a password (loader, bridge); Wi-Fi-only boards; Ethernet PHYs other than LAN8720, IP101, RTL8201 and W5500 (generic, DP83848, KSZ80xx).
- Migration bridge: https and the real release server (GitHub), boards other than ESP32-4M, ESP32-16M-EZSP and ESP32-16M, Zigbee devices after the migration.
- A real power cut during any flash write on hardware; secure boot / flash encryption.
- MQTT update entity end to end; automatic update check timing.

By design not covered
- The bootloader in the bridge simulation is a model; the real bootloader's behaviour was only seen through the resets listed above.
