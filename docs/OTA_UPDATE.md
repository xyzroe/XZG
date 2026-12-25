# Firmware / filesystem update from GitHub (design + contract)

Status: implemented and hardware-tested on 2026-12-23 (branch `feat/persist-loader`; ESP32 4 MB and ESP32-S3 8 MB, LAN release
server). Source of truth for all parts (core C, MQTT, web, release tooling). Overview and what was not tested:
[STORAGE_AND_UPDATES.md](STORAGE_AND_UPDATES.md), [TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md](TEST_REPORT_PARTITIONS_LOADER_MIGRATION.md).

## Identity of a build
Build metadata, all derived from git at CMake time (top-level `CMakeLists.txt`), passed as compile definitions to `main`:
- `VERSION` (exists) = `"YYYYMMDD (<git short>[-dirty])"` — shown to users, also the `version` in the release manifest.
- `XZG_COMMIT` = 7-char short hash of HEAD (`-dirty` appended if the tree is dirty).
- `XZG_COMMIT_TS` = committer unix time of HEAD (integer literal). Ordering of builds: a release is *newer* iff `manifest.ts > XZG_COMMIT_TS`.
- `XZG_FS_REV` = 7-char hash of the last commit touching `websrc/` (`-dirty` if `websrc/` has uncommitted changes). The firmware *expects* the LittleFS image with this revision.
- `XZG_RELEASE_TAG` = `v<commit date YYYYMMDD>-<7-char hash>` (tag of the GitHub release of this exact commit).
The LittleFS image carries `fsrev.txt` (root of `fs_data`, content = `XZG_FS_REV`, written by CMake after the web build). FS is *stale* iff `/fs_data/fsrev.txt` is missing or differs from `XZG_FS_REV`.

## Release manifest (`manifest.json`, schema 2)
```json
{"schema":2,"version":"20261224 (abc1234)","tag":"20261224","commit":"abc1234","ts":1798000000,"notes":"<=200 chars","url":"https://...",
 "variants":{"esp32-4mb":{"chip":"esp32","flash":4,
   "app":{"file":"...","size":1700000,"sha256":"<hex>"},
   "fs":{"file":"...","size":720896,"sha256":"<hex>","rev":"1a2b3c4"}}},
 "loaders":{"esp32":{"version":"...","proto":2,"file":"...","size":700000,"sha256":"<hex>"},"esp32s3":{...}},
 "certs":{"seq":1,"file":"...","size":16384,"sha256":"<hex>"}}
```
- URLs: `XZG_RELEASE_BASE` (main/ldr_proto.h, the only place) + `/latest/download/manifest.json` or `/download/<tag>/<file>`. Test server in the LAN: `XZG_RELEASE_BASE=http://<host>:<port> tools/build_variant.sh ...`.
- Parser: `main/fwupdate_manifest.h` (host test `tools/test/fwupdate_manifest_test.c`, also checks a real file). At most 8192 bytes.
- A device takes only its own `variants` entry. The name is built at run time from the chip and the **installed partition table** (a 16 MB chip with the 8 MB table is `*-8mb`), plus `-octal` for an image with octal PSRAM or `-solo` for a chip with one CPU core. No entry = the release is refused. A foreign table has no name and gets no updates.
- `fs.size` must equal the size of the `littlefs` partition, `app.size` must fit `app0`.
- `loaders` and `certs` are optional. A bad entry, or a loader with an older protocol than the firmware's, is ignored and does not block the app update.
- Schema 1 files with `variants` are read too. Their top-level `app`/`fs` are never used.

## Device behaviour (`main/fwupdate.{c,h}`, ota.c refactored to share the flash writer)
- States: `idle, checking, downloading_fw, downloading_fs, downloading_loader, rebooting, error` (+ progress 0..100 of the current phase).
- Check: manual (web button / MQTT / api) or automatic when `updAutoCheck` is on (first ~2 min after network is up, then every 24 h). Result is kept in RAM (`available`, `latest`, `tag`, `url`, `notes`, `lastCheck`).
- Install (only when `available`; refused while busy / flash mode / low heap / without a loader): the app checks that the file is there with the right size, stores the release tag and time (NVS `fwu/tag`, `tagTs`), writes the loader command and restarts into the loader: op 6 (app + web FS: url/size/SHA-256 of both) when the installed loader reported protocol >= 2, the release has a web FS file that is there with its size and its `rev` differs from the running web files; otherwise op 1 (app only). The loader downloads into `app0` (and with op 6 into `littlefs`), checks the hashes and starts it. The app's own FS update stays as the fallback (op 1, manual upload, USB flash, a web FS the loader could not write). Same path for the web button, MQTT/HA and the automatic install. The previous app is gone then.
- Confirmation: 30 s after the start the app marks itself valid. After 10 minutes it copies `cand_*` (what the loader installed) to `last_*` (last good release); a build that crashes in between does not replace the good one. If it does not get there, the bootloader starts the loader. A board flashed over USB learns `last_*` from a check that finds its own build; any other build is recorded only by version and SHA-256 (`good_*`), to be uploaded again by the owner.
- Crash loop of a confirmed app: 5 crash resets without 10 minutes of uptime in between -> loader with op 7 (recovery). The counter is in NVS (`ldr/crash`, one build); a normal restart or power-on neither raises nor clears it.
- Automatic install takes a release once: when it was handed to the loader before and another build is running, only the user can start it again.
- Loader and certs: 45 s after the network is up, once per build (NVS `fwu/ptRev`, `ptTry`), when the app is confirmed and the filesystem is current, the app compares both with the release it came from and writes what differs. A board without a loader gets one this way. Loader: pass 1 checks the download, pass 2 writes, then the flash is read back. A reset in between is harmless: otadata still points to the app and the job runs again. At most 3 writes per build; a manual check does not reset this. Certs: only the inactive one of the two copies is written.
- Forced FS update: on boot, when FS is stale: wait for network, fetch manifest of the NVS tag (fallback `XZG_RELEASE_TAG`), require `manifest.fs.rev == XZG_FS_REV`, pass 1 = download + hash only (verifies the file before touching flash), pass 2 = unmount, erase, write, verify hash, reboot. Max 3 attempts per `XZG_FS_REV` (NVS counter), then give up with `error`; the web banner stays. Runs regardless of `updAutoCheck` (the firmware needs its FS).
- `POST /update` takes only a LittleFS image. An app image gets 409: send it to the loader (docs/PARTITIONS.md, "Restart into the loader"). One lock (`ota_busy()`) for upload and updater.
- Details: an FS attempt is counted when the release is missing/invalid or the erase starts; network/memory errors before that retry with backoff (1..60 min) uncounted. A manual check (web/MQTT) resets the counter and retries the FS. NVS `fwu/fsBad` marks an unfinished FS write (also an interrupted upload) as stale. Development builds (`-dirty`/`nogit` FS rev) report `fsStale` but never fetch. Any deliberate restart confirms the running app. Needs ~32 KB free heap (18 KB block) beside the 10 KB task (`CONFIG_MBEDTLS_DYNAMIC_BUFFER`).

## API (additive; existing numbering/shape untouched)
- `GET /api?action=1&param=update` → `fwu_json()`:
  `{"state":"idle","progress":0,"available":false,"checked":0,"current":"<VERSION>","latest":"","tag":"","url":"","notes":"","fsStale":false,"fsRev":"<XZG_FS_REV>","fsCur":"<file or ''>","error":"","auto":false,"repo":"xyzroe/XZG_esp-idf"}`
  (`checked` = unix time of the last successful check, 0 = never).
- `GET /api?action=8&cmd=21[&tag=<tag>]` check now (async, returns `ok`; with `tag` it checks that release, e.g. one picked in the web release list, and it is installable when it differs from the running build); `cmd=22` install (409 + reason text when refused).
- Root JSON (`getRootData`) gets `updAvail` (bool), `updLatest`, `updState`, `updProgress`, `fsStale`.
- Settings on General (`/saveParams`, system config): `updAutoCheck` (bool, default off). The repository is fixed (`FWU_DEFAULT_REPO` = `xyzroe/XZG`), not configurable. Existing `updCheckTime/updCheckDay/updAutoInst` stay untouched/unused.

## MQTT / Home Assistant (`update` platform)
- Discovery `<haPrefix>/update/<deviceId>/fw/config`: `device_class firmware`, `state_topic <topic>/update` (JSON), `command_topic <topic>/cmd/update`, `payload_install "INSTALL"`, `latest_version_topic`-less (everything from the JSON), availability = `<topic>/status`, same device block.
- `<topic>/update` JSON (retained 0): `{"installed_version":VERSION,"latest_version":X,"title":"XZG firmware","release_summary":notes,"release_url":url,"in_progress":bool,"update_percentage":int|null}`; when no update is available `latest_version == installed_version`. Published after each check, on state change and (throttled to 1/s, only on % change) during install.
- Button `Check for updates` → `<topic>/cmd/updcheck`. Install payload `INSTALL` on `<topic>/cmd/update`.
- Hook: `fwu_set_listener(cb)`; mqtt registers it in `mqtt_start`.

## Web
General: "Automatic update check" switch + repo field. Tools (or About): card *Firmware update*: current/latest version, last check time, buttons *Check* / *Install*, progress bar, error, FS-outdated warning. A badge/notice on the main page when `updAvail` or `fsStale`. i18n keys in all `websrc/json/*.json`.

## Release procedure (CI, `.github/workflows/release.yml`)
Variants: `esp32-4mb`, `esp32-8mb`, `esp32-16mb`, `esp32s3-4mb`, `esp32s3-8mb`, `esp32s3-16mb` = chip + flash size, set in main/CMakeLists.txt from the target and the partition table (docs/PARTITIONS.md). Zigbee is in all of them.
- NO automatic run on push to `master` (private repo: Actions minutes are a monthly budget). Nightly is refreshed by hand: dispatch `release` with `publish=nightly` (forces the full scope) -> prerelease `nightly`: tag `nightly` is force-moved to the commit, assets replaced (one stable URL `releases/download/nightly/...`, no tag/release spam; `nightly` is a prerelease so `releases/latest` never points at it).
- Stable: `git tag 20261215 && git push origin 20261215` (second release the same day: `20261215.1`, `.2`, ...). CI builds with `XZG_VERSION_DATE`/`XZG_RELEASE_TAG` = tag, so firmware `VERSION` = `"20261215 (<hash7>)"` and `XZG_RELEASE_TAG` = `20261215`.
- Manual `workflow_dispatch`: `scope=quick` (default: 2 app variants + host tests, ~15 min) or `scope=full` (everything, ~100+ min), build only (artifacts); `publish=nightly` on master refreshes the nightly. Do builds/tests locally first.
Assets (tools/release/make_release.py, schema 2). Per variant V (9: esp32 and esp32s3 x 4/8/16 MB, esp32s3 8/16 MB `-octal`, esp32 4 MB `-solo`) and tag T: `xzg-V-T.bin` (app, goes to app0), `xzg-V-T-fs.bin` (LittleFS), `xzg-V-T-boot.bin`, `xzg-V-T-ptable.bin`, `xzg-V-T-full.bin` (clean install, flash at 0x0: bootloader, table, app, loader, LittleFS, certs; nvs, otadata, persist and coredump stay 0xFF, but flashing it at 0x0 ERASES nvs and persist, so it wipes settings and Zigbee data). `flash.json` lists, per variant, every file with its offset for a flash that keeps nvs and persist (write each file at its offset, skip otadata). Per chip `xzg-loader-C-T.bin` (esp32, esp32s3), `xzg-certs-T.bin`, `xzg-bridge-esp32-T.bin`. `manifest.json` (schema 2, at most 8000 bytes): `version, tag, commit, ts, notes, variants{V:{chip,flash,version,commit,app{file,size,sha256,max},fs{...,rev},full{...,offset,erases}}}, loaders{C:{version,proto,cores,file,size,sha256}}, certs{seq,...}, bridge{esp32:{...}}`; no top-level app/fs (older firmware reports an unknown schema instead of fetching an image that does not fit its table). A device takes only the entry of its own variant (name built at run time). CI gates (size_report.py): app <= 90 % of app0, loader <= 90 % of its slot, web files <= 85 % of littlefs.
Local: `idf.py build && idf.py merge-bin && tools/release/make_release.py [--tag T] esp32=build` writes `dist/`. Check: `python3 tools/test/release_test.py`.

## Legacy channel (Arduino XZG devices, `releases:latest/xzg.json`)
Legacy firmware (xyzroe/XZG up to 20261115) reads `https://raw.githubusercontent.com/xyzroe/XZG/refs/heads/releases/latest/xzg.json`
at boot and every 6 h. If `version` is newer for its `compareVersions` (number before the first dot, then the rest as a string:
`20261228` > `20261115`, but `20261115.1` is **not** newer than `20261115`, and `nightly` never is), the UI shows "update available";
a click downloads `releases/download/<version>/XZG_<version>.ota.bin`. A stable release carries that file as a copy of the bridge
(make_release.py `--legacy-alias`), so the click installs the migration bridge. Hazard: if `fs_sha` is present and differs from
`/x/commit` (or `/x/commit` is missing) the device downloads `XZG_<version>.fs.bin` at boot and writes LittleFS without asking;
the new `xzg.json` therefore has no `fs_sha` and releases never contain `XZG_*.fs.bin` (a 404 writes nothing).
- Switch: Actions -> `legacy_offer` (`tag`, `mode=offer`, `dry_run=true` first, then `false`). `tools/release/legacy_offer.py` refuses
  unless the tag is Latest, `latest/download/manifest.json` is that tag with a bridge, `XZG_<tag>.ota.bin` == bridge (sha256), no
  `XZG_<tag>.fs.bin`, and the legacy logic replay (`tools/release/legacy_sim.py`) shows the update without an FS write.
  Commits on `releases` are authored by `vars.RELEASE_AUTHOR_NAME/EMAIL` (default `xyzroe <i@xyzroe.cc>`).
- Rollback: same workflow, `mode=restore` (writes the pre-switch 20261115 file back byte for byte).
- Every later stable release should switch too (the bridge embeds the tables of its own tag); automatic switching from release.yml
  is a follow-up, today it is the manual workflow.
- Check locally: `python3 tools/test/legacy_offer_test.py` (mock GitHub; also checks the port against the legacy sources in
  `~/xzg_development/XZG` or `LEGACY_REPO`); `tools/release/legacy_sim.py --device-version 20261115 --commit f8fa7af` = what a
  real legacy device sees right now.
