# Migration from legacy XZG (Arduino) to the loader layout

**There is no way back to the old firmware from the web UI once step 5 is done. Before step 5 the old firmware returns by itself (15 min timeout / rollback). Flashing the old firmware over a USB cable works (tested: `XZG_20240914.full.bin` written at offset 0x0 with esptool on a board that ran the new layout; it boots and serves its web page), but it erases the new layout and all settings.** Do not power the device off: the migration usually takes about 8 minutes, up to 15+ minutes on a 4 MB board without PSRAM (#367).

A device with the old [XZG](https://github.com/xyzroe/XZG) firmware (Arduino, **layout A**) cannot be updated over
the air to XZG_esp-idf: other app format, other partition table. The **migration bridge** (`tools/bridge`, ESP32 only)
does it over the network. It is a small IDF firmware that is uploaded through the update page of the old firmware,
moves the settings, installs the permanent loader, and the loader installs the app and the web files.

| Document | Content |
|---|---|
| this file | the flow for users and testers, settings mapping, limits, release checklist |
| [tools/bridge/README.md](../tools/bridge/README.md) | internals: flash plan, journal, finisher, flash size checks, host simulation, hardware log of the current bridge |
| [tools/bridge/MIGRATION.md](../tools/bridge/MIGRATION.md) | import layer details, fixtures, and the results of the first bridge generation (2026-12, two app slots) |
| [STORAGE_AND_UPDATES.md](STORAGE_AND_UPDATES.md) | the layout it migrates to |

## 1. Legacy layout A

Decoded from the release images; `tools/bridge/partitions_legacyA.csv`. Releases 20240914, 20241001 and 20261115 carry
this table; 20240914 and 20261115 were migrated on hardware.

| Partition | type / subtype | offset / size | Goes to |
|---|---|---|---|
| `nvs` | data / nvs | 0x9000 / 0x5000 | stays (settings are imported into its namespace `storage`) |
| `otadata` | data / ota | 0xE000 / 0x2000 | stays, blanked at the end |
| `app0` | app / ota_0 | 0x10000 / 0x140000 | new `app0` (bigger) |
| `app1` | app / ota_1 | 0x150000 / 0x140000 | on 4 MB: `loader` + `persist`; on 8/16 MB: `app0` |
| `spiffs` | data / spiffs | 0x290000 / 0x160000 | on 4 MB: `littlefs`, `coredump`; on 8/16 MB: `app0` |
| `coredump` | data / coredump | 0x3F0000 / 0x10000 | on 4 MB: `certs`; the two first sectors hold the bridge journal |

Older tables of XZG_esp-idf itself: section 8. Any other table is refused and the old firmware starts again. Zigbee devices are not carried over as paired devices
(the new firmware runs its own coordinator); re-pairing after the migration was not part of the hardware tests.

## 2. The bridge flow

The bridge is a real run only with `-D BRIDGE_REAL_RUN=1`; without it, it is a **dry run**: import settings into NVS,
download and check everything, start the old firmware again, no other flash write.

| Step | What | Power cut / reset then |
|---|---|---|
| 1 | Start: table, journal, NVS and flash content decide what is next | - |
| 2 | Fresh start: above 4 MB a test write at both ends of the new area | old firmware intact; the bridge starts again (or the old firmware, if it uses the IDF rollback) |
| 3 | Import of the settings, network up, status page | same |
| 4 | Check: manifest, sizes, all four files on the server, embedded payload | same |
| 5 | **Countdown 30 s**: the last chance to cancel (`storage/migrated` is not written yet). Then `otadata` -> bridge and the marker are written = **point of no return** | same |
| 6 | Only if the bridge runs in app1: copy itself to app0, `otadata` -> app0, restart | repeated |
| 7 | Loader and certs to their final places; SHA-256 of the flash content | repeated |
| 8 | `persist` blank (the app formats only a blank one), first sectors of `littlefs` and coredump blank | repeated |
| 9 | Old settings erased (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`), loader command written (op 6: app + web files of the same release) | repeated |
| 10 | Everything of 7-9 verified again | repeated |
| 11 | **Finisher: bootloader, then partition table** | **fatal window; USB needed**: 0.20 s from an IDF bootloader (section 8), 0.52-0.57 s from the old XZG |
| 12 | `otadata` blank, reset: the bootloader starts the loader | bridge or loader starts, both continue |
| 13 | Loader: app + web files ([LOADER.md](LOADER.md)); the app overwrites the bridge | loader repeats |

- **Resumable.** After step 5 there is no way back to the old firmware, but every step up to 11 is repeated from the
  flash content until it is done: a reset at any point before the finisher ends on the status page with *Try again*
  (own access point after 60 s without a network), or the migration just goes on. Failed downloads are repeated with a
  fresh manifest. A reset while the loader installs the app: the loader repeats (done bits).
- **Fatal windows** (only here a cut needs USB): the bootloader write (measured: 136-144 ms from an IDF bootloader, where only 2 of 7 sectors differ, 449-504 ms from the old XZG) and the partition table
  write (47-67 ms). The order bootloader first is deliberate: the new bootloader also starts the old table, the old
  bootloader refuses the 8 and 16 MB tables. The `otadata` write after them (88-128 ms) is not fatal. Before the
  finisher the bridge checks the loader and the embedded bootloader as complete images (segments, checksum, SHA-256,
  chip, revision) and switches Wi-Fi off. Watchdogs are off for the finisher because one ROM sector erase can take
  longer than 300 ms.
- **No network or no release for 15 minutes** before step 5: the old firmware is started again by itself.
- **Do not power off** from *copying bridge to app0* on. The page shows the time that is left in the countdown.
- Flash size comes from the flash chip id (`esp_flash_get_physical_size`), not from the image header (all old images say
  4 MB). Unreadable, or a chip that holds less than its id says (wrap-around check, test write at both ends above 4 MB)
  -> 4 MB layout. The choice is kept in the journal.
- On 4 MB the new areas overlap the old app1 and spiffs; on 8 and 16 MB they lie above 4 MB.
- Journal: two sectors from 0x3F0000, for the 8 MB tables of section 8 from 0x7F0000 (in no range the bridge writes, on any layout).

## 3. Settings mapping

Imported on every start before the point of no return (so a cancelled run may be repeated after editing the old
settings). The legacy Arduino `Preferences` namespaces are read only and mapped to the IDF JSON blobs in NVS
`storage` (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`); absent keys get the IDF
defaults. A blob is written only when at least one legacy key of that namespace was really read. Key list:
`tools/bridge/main/legacy_import.c`.

| Legacy (namespace) | New (`storage/...`) | Rule |
|---|---|---|
| `network-config`: `ethEnbl`, `ethDhcp`, `ethIp`, `ethMask`, `ethGate`, `ethDns1/2`, `wifiEnbl`, `wifiSsid`, `wifiPass`, `wifiDhcp`, `wifiIp`, `wifiMask`, `wifiGate`, `wifiDns1/2` | `network-config` | copied |
| `system-config`: `timeZone` | `system-config` | IANA name copied as is |
| `system-config`: `ntpServ1`, `ntpServ2` | `network-config` | NTP moves to the network settings |
| `system-config`: `webAuth`, `webUser`, `webPass` | `accessCfg` | login on: same name and password in the new firmware (stored as a salted hash). Name longer than 32 characters, or empty name / password: not carried over |
| the other keys of `system-config` | `system-config` | copied |
| `mqtt-config` (server, port, user, pass, topic, HA prefix, intervals) | `mqtt-config` | copied |
| `vpn-config` (WireGuard keys, addresses, endpoints) | `vpn-config` | copied when the namespace exists |
| `hw-config` (or `/configHw.json` in the old LittleFS): `board`, `addr`, `pwrPin`, `mdcPin`, `mdiPin`, `phyType`, `clkMode`, `zb*Pin`, `btn*`, `led*`, `uartSel*` | `hw-config` | board name, Ethernet pins/PHY/clock, UART1 pins, misc pins |
| `system-config`: `serialSpeed` | `hw-config.baud` | `serialSpeed` / 9600 |
| `system-config`: `socketPort` | `hw-config.tcpPort` | copied |
| `system-config`: `tempOffset` | `system-config` | **sign inverted** (legacy shows raw - offset, the new firmware raw + offset) |
| - | `hw-config.role` | UART1 role = Z-Stack (1) |
| `hostname`, `refreshLogs`, `upd*`, `autoIns`, `zbRole`, `zbFw`, `wifiPwr`, `wifiMode`, `IPv6`, `hn*` | - | dropped (the device name is derived from the MAC) |

Board status after the import: name known to the bridge -> `HW_USER` (4); legacy `Multi_<n>` (several boards with the same
pins) -> every board with identical eth/uart1/misc pins becomes a candidate: one -> `HW_AUTO` (1), several ->
`HW_CONFIRM` (2) with the first one applied, none -> `HW_MANUAL` (3). Secrets are never logged (`***`).

- Legacy 20240914 has **no `hw-config` in NVS**: the board lives in the old LittleFS `/configHw.json`; the bridge mounts
  `spiffs` read-only for it.
- **Unverified:** the legacy `phyType` index -> IDF PHY name (assumed Arduino enum order: LAN8720, TLK110, RTL8201,
  DP83848, DM9051, KSZ8041, KSZ8081). If Ethernet does not come up after the migration, set the PHY on the Hardware page.
- Zigbee after the migration was not part of the hardware PASS criterion ("new app runs, 12 test settings kept").
- Real-device fixtures (settings of a test device, secrets masked): `tools/bridge/test/fixtures/`.

## 4. How to run it

Needs: a release with a `manifest.json` (schema 2) that the device can reach, app + web files + loader + certs of that
release, the bridge binary for ESP32 (`xzg-bridge-esp32-<tag>.bin` in a release), and the device on the network with the
old firmware's web page reachable.

1. Build (or take it from a release):
   ```
   . ~/esp/idf_env_x64.sh
   for m in 4 8 16; do tools/build_variant.sh esp32-${m}mb bootloader partition-table; done
   tools/bridge/gen_payload.sh          # payload/ = bootloaders and tables of the three sizes
   cd tools/bridge && idf.py -B ../../build-bridge -D BRIDGE_REAL_RUN=1 -D SDKCONFIG=../../build-bridge/sdkconfig build
   ```
   Size gate `FP_BRIDGE_MAX` 1 MB (old app slot 0x140000 = 1.25 MB). Host tests: `tools/bridge/test/run.sh`.
2. Release server: `XZG_RELEASE_BASE` (main/ldr_proto.h). For tests in the LAN build with
   `-D XZG_RELEASE_BASE=http://<host>:<port>` and serve a release directory with `python3 -m http.server`.
   Such a **test build** also takes another manifest at run time: `http://<bridge>/?manifest=<url>`. A release build
   has neither: https and the built-in address only.
3. On the old firmware's update page upload the bridge (`.bin`) like a firmware update. The old firmware reboots into it.
4. Open the address of the device (the page of the old firmware may have to be reloaded). The bridge page shows the steps, the check of the files and the
   facts of the plan, then the **countdown (30 s)** with *Cancel, keep the old firmware*. After the countdown the migration runs by itself. Then the loader installs app + web files
   and the new app starts with the imported settings. The page can stay open all the time: it follows the loader and ends with *Migration done*
   and a button that opens the new firmware.

   ![Countdown, loader download, loader at work, done](bridge/page-en.png)

   Errors: no release found, broken download (both are repeated by themselves), a failure that waits for *Try again* (this one is a preview, not a real run).

   ![Errors](bridge/page-errors.png)
5. Dry run to see what would be imported: build without `BRIDGE_REAL_RUN`.
6. Hardware test script: `tools/bridge/test/hw/hw.py` (erases the settings of the board; needs the old firmware on it).

USB recovery for a board that fell into the fatal window: flash the new `-full.bin` at 0x0 with esptool (erases NVS =
settings are lost), or each file of `flash.json` at its offset (keeps the imported settings in NVS), or the old
firmware image.

## 5. Limits

| Limit | State |
|---|---|
| ESP32 only | by design (the legacy XZG is ESP32 only) |
| Single-core ESP32 (ESP32-SOLO-1) | needs a release with the variant `esp32-4mb-solo`; the bridge recognizes the chip and takes only that one. It looks for it before it writes anything: without one it says so on its page and starts the old firmware again (button, or after 5 minutes). Migration with the single-core images: tested on a dual-core board that was made to report one core, **not on a real ESP32-SOLO-1** |
| Flash 4 MB | tested on hardware (2026-12-23): two old releases, bridge in app0 and app1, resets in every step, see the test report |
| Flash 8 and 16 MB | 16 MB: tested on hardware from an 8 MB IDF table (section 8); from layout A, and 8 MB: **only simulated** |
| Table must be layout A or one of section 8 | other tables: refused, old firmware starts again |
| https and the real release server | current bridge: **not tested on hardware** (tests used plain http in the LAN). The first bridge generation did https to github.com with a redirect |
| Wi-Fi only boards | not tested (test board: Ethernet). After 60 s without a network the bridge opens an access point |
| Other boards than the tested ESP32 board | not tested |
| Loader refused by the bootloader, failing flash sectors, broken NVS | simulated only |
| Secure boot / flash encryption | refused by the bridge (checks chip and table) |

## 6. Security note

- During the migration **the loader page has no password.** The bridge writes the loader command (op 6) itself, so no
  one-time token exists: anyone on the LAN can reach the loader's page and its POST requests (`/upload`, `/boot`,
  `/wifi`, ...) from the finisher until the new app starts (end of step 11 to the end of step 13; longer when
  downloads are retried). Owner decision: accepted for a recovery/update tool. The same is true later whenever the
  loader is started by a reset or power cycle (token lost), see [LOADER.md](LOADER.md).
- The loader talks to the release server over https and refuses https without the roots in `certs`. It downloads plain
  http **only** when the SHA-256 came with the command: a wrong file is refused before the erase.
- The old web login/password is imported as the new one. A device without one stays without one.
- Test builds (`XZG_RELEASE_BASE=http://...`) accept plain http and a manifest override from the page URL: **never ship
  a test build**.
- Secrets (Wi-Fi, MQTT, WireGuard keys) are copied inside the device (NVS to NVS), erased with the old namespaces in
  step 9, and never logged.

## 7. Checklist before a public release of the bridge

- [ ] Releases published where devices can read them: a public repository with `manifest.json`, app, web files, loader,
      certs and bridge per tag (today: tests use a LAN server; the built-in address has to carry these files).
- [ ] One full run against the **real release server over https** (GitHub: TLS chain, redirect to the CDN), on a 4 MB board.
- [ ] Zigbee after the migration: coordinator up; devices re-pair, documented.
- [ ] Ethernet PHY mapping (`phyType`) checked against the legacy source, or the Hardware page documented as the fix.
- [ ] A board with 8 or 16 MB migrated once (writes above 4 MB proven on hardware), or the bridge documented as
      "4 MB proven, 8/16 MB at own risk".
- [ ] A Wi-Fi-only board migrated once (countdown page reachable, access point after 60 s).
- [ ] `manifest.json` <= 8192 bytes; bridge <= 1 MB; CI green (8 apps, 2 loaders, bridge, host tests).
- [ ] A release build (no `XZG_RELEASE_BASE` override): no http, no manifest override.
- [ ] The tag is `YYYYMMDD[.n]` and newer than `20261115` (legacy `compareVersions` compares the number before the first dot;
      `nightly` or `v1.0` are never "newer").
- [ ] The release is **Latest and not a prerelease** (release.yml: `--latest`, then `gh release edit --prerelease=false --latest`
      and the "Verify published release" step). The bridge reads `/releases/latest/download/manifest.json`; on a prerelease
      it finds the old 20240914 release, waits 15 minutes and goes back to legacy.
- [ ] The release has `XZG_<tag>.ota.bin` = byte copy of `xzg-bridge-esp32-<tag>.bin` (make_release.py `--legacy-alias`,
      on for numeric tags, refused for nightly; manifest `bridge.esp32.legacy`). The legacy updater downloads
      `releases/download/<version>/XZG_<version>.ota.bin`, the legacy "GitHub releases" list offers every release with a
      `.ota.bin` asset.
- [ ] The release has **no** `XZG_<tag>.fs.bin` (make_release.py refuses it): legacy `checkFileSys()` writes that file to
      LittleFS at boot without asking whenever `fs_sha` in `xzg.json` differs.
- [ ] Go-live for legacy devices is a separate manual switch: `releases:latest/xzg.json` -> the new tag, without `fs_sha`
      (`legacy_offer` workflow, dry run first; restore mode writes 20261115 back).

## 8. Upgrading boards that run the previous (two-OTA) IDF layouts

Builds of XZG_esp-idf before the loader layout (up to 2026-12-22) had two app slots and no `loader`, `persist`, `certs`. Their OTA writes an app
slot only, never the partition table, so they need the same bridge once. Boards with USB: `xzg-<variant>-<tag>-full.bin` is simpler (erases the settings).

| Old build | Table | How |
|---|---|---|
| ESP32 4 MB, `partitions.csv` | app0 0x10000, app1 0x1A0000 (first version: 0x150000) | bridge over the network |
| ESP32 8 MB, `partitions_8mb.csv`, `partitions_8mb_esp32_zb.csv` (also on a 16 MB flash) | app1 0x310000 / 0x3A0000 | bridge over the network |
| ESP32 4 MB with Zigbee, `partitions_4mb_zb.csv` | one app slot | no OTA possible: USB |
| ESP32-S3 | `partitions_8mb.csv` | no bridge (ESP32 only): USB |

The new layout is chosen for the real flash size: an 8 MB table on a 16 MB chip becomes the 16 MB layout.

1. Upload the bridge. The old firmware takes the raw file as the request body, not a form:
   `curl -H "Content-Type: application/octet-stream" -H "Expect:" --data-binary @xzg-bridge-esp32-<tag>.bin http://<ip>/update`
   (the web page of the old firmware does the same).
2. The board restarts into the bridge, same address: the page shows the table found, the flash size, the plan and a log. Check that the layout is
   the one for the chip (`flash 16 MB, layout 16 MB`), otherwise press *Cancel* within the 30 s countdown.
3. From there as in section 2. Settings stay as they are in NVS, nothing is imported.
   The download and flash phase took about 2 minutes in a LAN test; the whole migration (bridge, loader, app and web files) takes **usually about 8 minutes, up to 15+ minutes on a 4 MB board without PSRAM** (#367). Do not power off; the page may look stalled.
   The serial bridge keeps the old `socketPort` (default 6638). If Zigbee2MQTT / ZHA reports "connection refused" after the migration, restart it: the port is refused while the board reboots and the client may stop retrying (cause not proven on a migrated board; a reboot of a test board (.86) refused the port for about 7 s and it opened again by itself).

A dry run (bridge built without `BRIDGE_REAL_RUN`) shows the same page, downloads and checks all files and starts the old firmware again. It proves
flash size, Ethernet and release server on the board before anything is changed; recommended for a board that nobody can reach by USB.

| Until | A crash, reset, power cut, or 15 min without network or release |
|---|---|
| end of the countdown | the old firmware starts again (rollback of IDF) |
| last step | the bridge continues by itself |
| last step (bootloader and table), 0.20 s measured | power cut: USB needed |
| afterwards | the loader continues |

Safest for a board without USB: have the old firmware run in `app1` before the upload, so that the bridge lands in `app0` and does not have to copy
itself; on a flash bigger than the old table the old firmware then stays whole until the last step.

### Procedure for a board without USB (done on ESP32-16M, 2026-12-24)

Bridge built with `XZG_RELEASE_BASE` of a server in the LAN; loader and app of the same release built **without** it, so that the board does not depend on
that server afterwards (the bridge hands over full URLs with SHA-256, the loader accepts plain http for those). Computer awake, address fixed, supply of the board untouched.

1. `gate.py NAME --mode dry --strap auto ...` with the dry-run bridge. Has to show the table, `flash 16 MB, layout 16 MB`, the PHY, `2 bootloader sectors differ`,
   the board profile, strapping with 0x20 (MTDI) clear, all files verified, and then the old firmware again. Anything else: stop.
2. Old firmware into the other slot by its own OTA until it runs from `app1` and `/partinfo` shows both slots `valid`.
3. `gate.py NAME --mode real --strap <value of step 1> ...` with the real bridge. The release server answers 404 for the app image until the script has seen every condition on
   the bridge page, so without the script nothing can start: after three attempts (about 80 s) the old firmware is back. In the countdown a mismatch or a lost page cancels.
4. Check `/partinfo`, `persistState`, network, Zigbee.

The script is `tools/bridge/test/hw/gate.py`. Rehearse it on a board with USB first, including `--mode hold` and `--mode latecancel`.

The bridge itself refuses, before the countdown, a board with an IDF table whose bootloader differs in more than 3 sectors, or whose NVS has fewer than 100 free entries.

Lost: Zigbee data in the old web FS (device list, names). Channel and PAN come from the radio, so the network stays; whether a device
shows up again without pairing was not tested.
