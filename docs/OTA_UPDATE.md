# Firmware / filesystem update from GitHub (design + contract)

Status: in implementation (2026-12-02). Source of truth for all parts (core C, MQTT, web, release tooling).

## Identity of a build
Build metadata, all derived from git at CMake time (top-level `CMakeLists.txt`), passed as compile definitions to `main`:
- `VERSION` (exists) = `"YYYYMMDD (<git short>[-dirty])"` — shown to users, also the `version` in the release manifest.
- `XZG_COMMIT` = 7-char short hash of HEAD (`-dirty` appended if the tree is dirty).
- `XZG_COMMIT_TS` = committer unix time of HEAD (integer literal). Ordering of builds: a release is *newer* iff `manifest.ts > XZG_COMMIT_TS`.
- `XZG_FS_REV` = 7-char hash of the last commit touching `websrc/` (`-dirty` if `websrc/` has uncommitted changes). The firmware *expects* the LittleFS image with this revision.
- `XZG_RELEASE_TAG` = `v<commit date YYYYMMDD>-<7-char hash>` (tag of the GitHub release of this exact commit).
The LittleFS image carries `fsrev.txt` (root of `fs_data`, content = `XZG_FS_REV`, written by CMake after the web build). FS is *stale* iff `/fs_data/fsrev.txt` is missing or differs from `XZG_FS_REV`.

## Release (GitHub Release, public repo required; device uses plain HTTPS, no token)
Tag `v<YYYYMMDD>-<hash7>`. Assets (fixed names):
- `XZG_esp-idf.bin` (app), `littlefs.bin` (FS image, always attached, even when unchanged), `manifest.json`:
```json
{"schema":1,"chip":"esp32","version":"20261202 (abc1234)","tag":"v20261202-abc1234","commit":"abc1234","ts":1764700000,
 "notes":"short text <=200 chars","url":"https://github.com/<repo>/releases/tag/v20261202-abc1234",
 "app":{"file":"XZG_esp-idf.bin","size":1049000,"sha256":"<hex>"},
 "fs":{"rev":"1a2b3c4","file":"littlefs.bin","size":720896,"sha256":"<hex>"}}
```
URLs: latest manifest `https://github.com/<repo>/releases/latest/download/manifest.json`; per tag `https://github.com/<repo>/releases/download/<tag>/<file>` (GitHub redirects to a CDN, `esp_http_client` follows). `<repo>` = `systemCfg.updRepo` (default `xyzroe/XZG_esp-idf`, validated `^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$`). Tooling: `tools/release/make_release.py` (+ `.github/workflows/release.yml`).

## Device behaviour (`main/fwupdate.{c,h}`, ota.c refactored to share the flash writer)
- States: `idle, checking, downloading_fw, downloading_fs, rebooting, error` (+ progress 0..100 of the current phase).
- Check: manual (web button / MQTT / api) or automatic when `updAutoCheck` is on (first ~2 min after network is up, then every 24 h). Result is kept in RAM (`available`, `latest`, `tag`, `url`, `notes`, `lastCheck`).
- Install (only when `available`; refused while busy / flash mode / low heap): download app → SHA-256 vs manifest → `esp_ota_end` → set boot partition → remember release tag in NVS → reboot.
- Forced FS update: on boot, when FS is stale: wait for network, fetch manifest of the NVS tag (fallback `XZG_RELEASE_TAG`), require `manifest.fs.rev == XZG_FS_REV`, pass 1 = download + hash only (verifies the file before touching flash), pass 2 = unmount, erase, write, verify hash, reboot. Max 3 attempts per `XZG_FS_REV` (NVS counter), then give up with `error`; the web banner stays. Runs regardless of `updAutoCheck` (the firmware needs its FS).
- App rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`): new image is marked valid after the web server runs ~30 s. (Old bootloaders ignore it, harmless.)
- Mutual exclusion with `POST /update` upload via one lock (`ota_busy()`).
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
- Every push to `master` -> prerelease `nightly`: tag `nightly` is force-moved to the commit, assets replaced (one stable URL `releases/download/nightly/...`, no tag/release spam; `nightly` is a prerelease so `releases/latest` never points at it).
- Stable: `git tag 20261215 && git push origin 20261215` (second release the same day: `20261215.1`, `.2`, ...). CI builds with `XZG_VERSION_DATE`/`XZG_RELEASE_TAG` = tag, so firmware `VERSION` = `"20261215 (<hash7>)"` and `XZG_RELEASE_TAG` = `20261215`.
- Manual `workflow_dispatch`: build only (artifacts); `publish=nightly` on master refreshes the nightly.
Assets per variant V and tag T: `xzg-V-T.bin` (app), `xzg-V-T-fs.bin` (LittleFS), `xzg-V-T-full.bin` (merged image, flash at 0x0 over USB); plus `manifest.json` and the legacy `XZG_esp-idf.bin`/`littlefs.bin` (= esp32, read by firmware before 2026-12-22). A device takes only `variants.{XZG_VARIANT}` (main/CMakeLists.txt; names must match the matrix); without that entry only the `esp32` image falls back to the top level, every other one refuses the release. One app slot (every table; app updates through the loader are in work): the update is shown, install is refused, the FS update works. Manifest: schema-1 top level (esp32, unchanged contract) + `variants.{V}` = `{chip, version, commit, flash, ptable, ota, app{file,size,sha256,max}, fs{file,size,sha256,rev}, full{file,size,sha256,offset}}`. Names do not contain the repo/owner; firmware should pick `variants[<own variant>]` (TODO in fwupdate.c).
Local: `idf.py build && idf.py merge-bin && tools/release/make_release.py [--tag T] esp32=build` writes `dist/`. Check: `python3 tools/test/release_test.py`.
