# Zigbee device options (homed parity)

Option lookup works like homed (`device.cpp` loads the description `options`, then `options.json` user options win):

1. `d->options` = user options (persisted in devdb `opt`, edited via `POST /api/zigbee/device/options`
   `{"ieee":"…","options":{"key":value,"gone":null}}` (merge; `null` deletes) or the web tab **Options**),
   plus the generic scaling dividers the firmware detects itself for devices without a description.
2. the description `options` object (`GET /api/zigbee/device` returns it as `descOptions`).
3. While a frame from endpoint N is parsed (or an action for endpoint N is sent), `"<key>_<N>"` wins over `"<key>"`
   (homed stores endpoint-specific options as `<key>_<ep>`). Code: `zbh_opt()` in `handlers/handlers.c`.

All handlers read options only through `zbh_opt*()`, so every option below works the same for description
options and user options.

## Options → support

| Option (homed source) | Status | Notes |
|---|---|---|
| `<property>ResetTimeout` (device.cpp:486, updateEndpoints resetValue) | yes, **generic** | any state key; every report touching the key re-arms the timer (also when the value is unchanged); value falls back to homed `resetValue()`: `false`; `lumiData` → `occupancy`; `warning` → `sirenMode:"stop"`, `strobe:false`; `<…>ResetTimeout_<ep>` per endpoint. Restored true values re-arm after boot / option change. 32 timers. |
| `<key>_<ep>` endpoint options (device.cpp:293) | yes, generic | see lookup rule 3 |
| `energyDivider`, `ac/dcVoltageDivider`, `ac/dcCurrentDivider`, `ac/dcPowerDivider`, `frequencyDivider`, `humidityDivider` | yes | same defaults as homed properties/common.cpp |
| `temperatureOffsetDivider`, `hysteresisDivider` (thermostat) | yes | |
| `battery.undivided`, `illuminance.raw`, `pressure.unit:"mmHg"` | yes | |
| `invertCover`, `invertControls`, `softwareToggle`, `transitionTime` | yes | actions/properties |
| `tuyaDataPoints`, `tuyaCustomCommand`, `<name>.enum/min/max/type` | yes | Tuya DP mapping |
| `multiEp` (ours) | yes | force `_<ep>` key suffix |
| `retain`, `availability` (ours: `availTimeout`, s) | yes | MQTT retain / offline timeout; homed name `availability` not aliased yet |
| expose options `unit/type/class/enum/min/max` | partly | passed to the web/discovery from the description; `round`, `icon`, `title`, `diagnostic`, `control`, `state`, `step` are HA-discovery concerns (stage "discovery") |
| `resetOnPowerOff` | no | homed zeroes listed keys when status turns off; small, next step |
| `logicalType`, `powerSource` override (device.cpp:330) | no | device record fields are set by interview only; needs a hook in core after options load |
| `customAttributes` / `customCommands` (device.cpp:558-601: clusterId/attributeId/dataType/divider/offset/reporting) | no | needs dynamic properties/actions + reporting config; biggest missing piece |
| `pollInterval` / `<…>Poll` | no | no poll scheduler yet |
| `ikeaBattery`, `ikeaCover`, `ikeaRemote`, `tuyaMagic`, `tuyaDataQuery` | no | vendor init quirks of the interview |
| `light` capability lists, `programType/programDataPoints/programTransitions/thermostatProgram` | no | thermostat schedules / light capability exposes not ported |
| `iasAlarm2`, `ptvo*` | no | not ported (no test device) |
| generic `*Offset` / `*Multiplier` / `*Scale` / `*Min/Max` clamp on any property | n/a | **homed has no such host-side mechanism**: `temperatureOffset`, `humidityOffset`, `pressureOffset` in homed descriptions are device attributes (exposes written to the device), handled as ordinary properties/actions. Host-side scaling in homed = the `*Divider` options above. Not invented here. |
| LUMI `actionResetTimeout` (ButtonAction → `hold`) | no | our `action` is an event key (published once, not kept in state); homed's hold emulation is not ported |

## Tests

`tests/zigbee/test_handlers.c`: `test_lumi_motion_golden` (real Aqara RTCGQ01LM frame, occupancy reset via timer),
`test_generic_options` (vibration reset with per-endpoint timeout, `lumiData`/`warning` mappings, restore,
S60 voltage golden frame with description divider vs user `acVoltageDivider_1`).

## CI and publishing

The library is built from HOMEd (`u236/homed-service-zigbee` + `u236/homed-common/expose.json`) by
`.github/workflows/zigbee-db.yml` and served as static files; the firmware does not store it.

* **Triggers:** nightly cron (03:17 UTC), `workflow_dispatch`, push to `tools/zigbee/**`, `components/xzg_zigbee/handlers/**`
  or the workflow. Feature-branch pushes only build + upload the artifact; nightly, dispatch (`publish`) and pushes to the
  default branch publish.
* **Upstream pin:** `tools/zigbee/upstream.env` (`HOMED_ZIGBEE_SHA`). Dispatch input `upstream_ref`: empty = pinned sha,
  `branch` = head of `HOMED_ZIGBEE_BRANCH`, or any sha/branch. Repository variable `ZIGBEE_DB_TRACK=branch` makes the
  nightly run follow the branch head.
* **Build:** `tools/zigbee/dbci.py --upstream <homed-service-zigbee> --common <homed-common> --out <db> --prev <previous db>`
  runs `dbgen.py` and `check_handlers.py` and writes `v1/index.json`, `v1/<hash>.json`, `meta.json` (schema, upstream
  and homed-common sha, models, generated, minFw, sizes, coverage), `coverage.json`, `report.md`. Deterministic: same
  input = same bytes (`generated`/`minFw` come from the upstream commit time, not the clock).
* **report.md** (also in the job summary): new / changed / removed models vs the previous build, handler names unknown
  to the HOMEd registry, models not converted, lists truncated on the device, firmware handler coverage
  (`check_handlers.py`: names in `zb_props_*[]`/`zb_actions_*[]` of `components/xzg_zigbee/handlers/*.c` vs the `p`/`a`
  lists of every description), sizes. `check_handlers.py --db <db>` alone prints the unsupported names with use counts.
* **Fails (exit 1, nothing published)** on schema regressions: index `schema` != 1 or changed vs the previous build,
  index not matching the files, a description over 32 KB (`ZB_LIB_MAX_DESC`) or index over 64 KB, a description with
  a wrong `s`, no identity or an unknown top-level key, model count dropping more than 20 % (`--max-drop`).
* **Publishing:** the result is committed to `TARGET_REPO@TARGET_BRANCH` (default: this repo, branch `zigbee-db`; dispatch
  inputs `target_repo`/`target_branch` or repository variables `ZIGBEE_DB_REPO`/`ZIGBEE_DB_BRANCH`). Pushing to another
  repo needs secret `ZIGBEE_DB_TOKEN` (fine-grained PAT, Contents: read/write on the target repo); otherwise
  `GITHUB_TOKEN` is used. A commit is made only when `v1/`, `meta.json` or `coverage.json` change.
* **Local run / test:** `python3 tools/zigbee/dbci.py --upstream ~/scratch/homed-zigbee-src --common ~/scratch/homed-common --out ~/xzg_development/zigbee-db-local`,
  then `python3 tools/zigbee/libserver.py --dir ~/xzg_development/zigbee-db-local` (zbLibUrl = `http://<host>:8099`).
  Host test: `tests/zigbee/run_dbci.sh` (part of `tests/zigbee/run.sh`; determinism, diff, regression exit code).

Build of d3a3898 (2026-12-12): 1215 descriptions from 636 records / 21 files (261 exact, 954 wildcard), index 13504 B,
total 1.32 MB, max file 28561 B, average 1078 B; 0 regressions; firmware covers every property/action of 916/1215
descriptions (top gaps: tuyaCoverMotor 71, tuyaDailyThermostatProgram 39, switchMode 35, tuyaOperationMode 24).

### Moving to the public repo xyzroe/xzg

`XZG_esp-idf` is private, so `raw.githubusercontent.com` needs a token there; the device must use a public repo.
1. Create `xyzroe/xzg` (public). Either publish there from this repo (fine-grained PAT with Contents write on
   `xyzroe/xzg` as secret `ZIGBEE_DB_TOKEN`, repository variable `ZIGBEE_DB_REPO=xyzroe/xzg`) or copy
   `tools/zigbee/{dbgen,dbci,check_handlers}.py`, `upstream.env`, `tests/zigbee/run_dbci.sh` and the workflow there
   (then also check out XZG_esp-idf's `components/xzg_zigbee/handlers` or pass `--handlers`).
2. Run the workflow once with `workflow_dispatch` (creates branch `zigbee-db`).
3. Device setting `zbLibUrl = https://raw.githubusercontent.com/xyzroe/xzg/zigbee-db` (no trailing slash, max 127
   chars); the client fetches `<zbLibUrl>/v1/index.json` and `<zbLibUrl>/v1/<hash>.json`.

### TLS, limits, cache

* `libclient.c` uses `esp_http_client` with `.crt_bundle_attach = esp_crt_bundle_attach` for every URL, so `https://`
  works with `CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y` (default common bundle, set in the S3 build). raw.githubusercontent.com
  currently chains `*.github.io` -> Let's Encrypt YR2 -> Root YR -> **ISRG Root X1**, which is in the IDF common bundle
  (`cmn_crt_authorities.csv`); checked with `openssl s_client -CAfile <ISRG Root X1 from cacrt_all.pem>` -> verify OK.
  Not yet verified on the device itself.
* GitHub raw answers with a strong `ETag` and `Cache-Control: max-age=300`; the client sends `If-None-Match`
  (304 = cached copy kept). New content is visible up to ~5 min after a publish (CDN cache).
* Client limits (`zb_lib.h`): description ≤ 32 KB, index ≤ 64 KB, cache ≤ 256 KB / 500 files LRU in
  `/fs_data/zb/lib`, index refresh once per day, negative cache 24 h, max 1 request/s. GitHub raw has no published
  rate limit for anonymous reads but throttles bursts; the 1 req/s gap and the ETag cache keep a device far below it.
