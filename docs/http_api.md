# HTTP API

The web interface, scripts and home-automation systems use the same HTTP server on **port 80**. Base URL: `http://<device-ip>` (or `http://<device-id>.local`, for example `http://XZG-1A2B.local`).

## Authentication

Login is enabled on the General settings page; with no password set, every endpoint is open.

| Method | Typical use | How |
|---|---|---|
| HTTP Basic | scripts, curl, any HTTP client | `Authorization` header, e.g. `curl -u admin:PASSWORD` |
| Session cookie | browsers | `POST /login` form (`username`, `password`) |

Details:

- Default user name is `admin`. Password length 4–32 characters, stored as salted SHA-256 in NVS.
- `POST /login`: success → `303` redirect to `/` plus `Set-Cookie: xzg_sid` (HttpOnly, SameSite=Strict, Path=/); failure → `303` redirect to `/login?e=1` after a 1 s delay.
- `GET /logout` clears the session and the cookie.
- Maximum 4 concurrent sessions; all sessions are dropped whenever access settings change.
- There is no CSRF token; the IP lists and the login are the only protection for POST endpoints.

### IP allow / deny lists

Optional IPv4 / CIDR lists on the General settings page:

- Up to 16 entries per list, **deny always wins**; a non-empty allow list blocks every other address.
- They apply only to the ticked services: **WEB** (web UI, API, OTA, file manager, logs), **BRIDGE** (TCP serial bridge), **BLE** (Bluetooth proxy).

Check order: IP list → `403 Forbidden`, then login → `401 Unauthorized`. Public routes (IP list only, no login): static files, captive-portal probes, `/login`, `/logout` and CORS `OPTIONS`.

## GET /api

`http://<device-ip>/api?action=N`

| Action | Name | Description |
|---|---|---|
| 0 | page | Settings-page form data, requires `&page=N` |
| 1 | param | Data object, requires `&param=X` |
| 2 | start WiFi scan | Starts a scan, returns `ok` or `error` |
| 3 | WiFi scan status | JSON `{scanDone, wifi[]}` |
| 8 | cmd | Runs a command, requires `&cmd=N` |

Any other action returns `501`; old IDs 4–7, 9–11: see [Removed endpoints](#removed-endpoints).

### action=0 — pages

`http://<device-ip>/api?action=0&page=N` (invalid page → `400`)

| Page | Content |
|---|---|
| 0 | root — dashboard data |
| 1 | General (includes the access `acc*` keys) |
| 2 | Network |
| 3 | UARTs |
| 4 | Security (empty) |
| 5 | Tools (same data as root) |
| 6 | About (empty) |
| 7 | MQTT |
| 8 | VPN |
| 9 | Hardware |
| 10 | Logs |
| 11 | reserved (was the removed MT page) |
| 12 | Bluetooth |
| 13 | Zigbee coordinator settings |
| 14 | Infrared settings |

### action=1 — parameters

`http://<device-ip>/api?action=1&param=X` (unknown param → `404`)

| param | Returns |
|---|---|
| `root` | Live dashboard state, see below |
| `hw` | Hardware info |
| `hwState` | `{status, attention, board, vendor, logo, css}` |
| `chip` | ESP chip: family, model, target, EMAC, Wi-Fi, UART count, temperature, `gpios[]`, `inputOnly[]` |
| `zbPing` | Zigbee coordinator radio ping (UART 1); `409 bridge busy` when busy |
| `zbVersion` | Coordinator radio info JSON + version (compatibility) |
| `update` | `{state, progress, available, checked, current, latest, tag, url, notes, fsStale, fsRev, fsCur, error, auto, repo}` |
| `ble` | Bluetooth state (mode, status) |
| `pinState` | UART control-line levels; optional `&uart=1|2` |
| `radioInfo` | Per-UART radio info; optional `&uart=`, `&refresh=`, `&identify=` |
| `timeZones` | List of time zone names |
| `logStat` | Network log statistics |

The `root` object groups its keys by area:

| Group | Keys |
|---|---|
| Hardware | hwRev, espModel, espCores, espFreq, espFlashSize, espFlashType, espPsram, espPsramHeapSize/Used, espPsramType, espPsramPkg |
| Ethernet | ethEnbl, ethMac, ethConn, ethSpd, ethDhcp, ethIp, ethMask, ethGate, ethDns1, ethDns2, ethIPv6 |
| Access point | apState, apName, apChan, apCli, apAuth, apAddr |
| Wi-Fi | wifiEnbl, wifiMac, wifiConn, wifiMode, wifiDhcp, wifiSsid, wifiRssi, wifiIp, wifiMask, wifiGate, wifiDns1, wifiIPv6 |
| System | uptime, deviceTemp, espCpu, localTime, espHeapSize/Used, espFsSize/Used, persistSize/Used, persistState (`ok`, `missing`, `corrupt`), espNvsSize/Used, ledPwrOn, ledModeOn, nightActive, flashMode |
| UARTs | u1/u2: cln, time, tx, rx, rstLvl, bslLvl, pinBusy; connectedSocket, connectedSocketStatus, workMode |
| Versions | VERSION, ldrVersion (loader), deviceId, idfVersion, gccVersion |
| Zigbee coordinator | zbOn, zbState, zbAdapter, zbLine (`uart1`, `uart2`, `tcp`), zbHost, zbCh, zbPan, zbDev, zbJoin, zbTx, zbRx |
| MQTT | mqConnect, mqBroker, mqConnectTime, mqPublished, mqReceived |
| WireGuard | wgEn, wgInit, wgConnect, wgDeviceAddr, wgRemoteAddr |
| BT / logging | bleOn, bleCln, logOn, logBad |
| Sensors / update | 1wTemp, updAvail, updLatest, updState, updProgress, fsStale, hwStatus |

### action=8 — commands

`http://<device-ip>/api?action=8&cmd=N` — successful commands return plain text `ok`; unknown cmd → `501`.

| cmd | Command | Arguments |
|---|---|---|
| 0 | Zigbee router reconnect | — |
| 1 | Zigbee coordinator reset | optional `&uart=1|2` (default 1); `409` if the role has no reset sequence |
| 2 | Zigbee coordinator BSL mode | `&uart=1|2`; `409` busy / no sequence |
| 3 | ESP restart | — |
| 4 | LAN (network) mode | — |
| 5 | USB mode | `&uart=1|2` |
| 6 | LED | `&led=0|1&act=0-5` |
| 13 | Factory reset (erases NVS) | — |
| 16 | Apply board profile | `&board=<name>` |
| 17 | Hardware re-detect | — |
| 18 | UART baud rate | `&uart=1|2&baud=1200..2000000` |
| 19 | UART role | `&uart=1|2&role=0..3` (0 Raw, 1 Z-Stack, 2 EZSP, 3 ZBOSS) |
| 20 | UART control pin | `&uart=1|2&pin=rst|bsl&level=0|1` (runtime only, not saved) |
| 21 | Check for firmware update | optional `&tag=<tag>` |
| 22 | Install available update | `409` + reason when refused |

## POST /saveParams

Saves one settings-page form. The body is `application/x-www-form-urlencoded` with a **maximum size of 4096 bytes**, `pageId=N` plus the page's form fields.

| pageId | Page | Notes |
|---|---|---|
| 1 | General | accAuth, accUser, accPass (4–32 chars), accListEn, accAllow, accDeny, accSvc*; changing deviceId restarts the device |
| 2 | Network | restarts the device |
| 3 | UARTs | uart1/2TcpPort 1–65535 (not 80, 443), uartNBaud, uartNMode (0 network, 1 USB, 2 local Zigbee coordinator) |
| 7 | MQTT | — |
| 8 | VPN | — |
| 9 | Hardware | pin values are validated |
| 10 | Logs | network log settings, applied without restart |
| 12 | BT | restarts the device |
| 13 | Zigbee | local coordinator settings (zbMode, zbAdapter, zbPort, zbUrl, zbBaud, zbChannel, zbLibUrl, zbMaxDev, network parameters); `ok` or `restart`; `400` with `badRequest` / `uartBusy` |

The response is `ok`, or `restart` when the device reboots (about 1 s later). Invalid values or access errors return `400` with a text message. Any other `pageId` (4, 5, 6, 11, unknown) returns `501 Saving this page is not implemented`.

## File manager (/fs/*)

All file-manager endpoints require authentication. Paths must be absolute and inside `/fs_data` or `/persist`, without `..` or `//`. `/persist` (Zigbee data) is read-only: writes return `403 persist is read-only`.

| Method and path | Query | Response |
|---|---|---|
| `GET /fs/list` | `path` | JSON `{path, total, used, heap, items:[{n, d, s}]}` |
| `GET /fs/get` | `path`, optional `dl=1` | File bytes; `dl=1` adds an attachment header |
| `POST /fs/put` | `path` | Raw body is the file content → `ok`; `409` during update, `413` no space, `411` empty |
| `POST /fs/del` | `path` | `409` if the directory is not empty |
| `POST /fs/mkdir` | `path` | `409` if it already exists |

## Firmware update (POST /update)

Takes only a **web files (LittleFS) image** (`-fs.bin`; the string `littlefs` at offset 8). The response is `OK` and the device restarts. An **application** image is refused with `409`: the app cannot overwrite itself, the loader installs it (see below). Only one update runs at a time.

## Loader handoff (POST /app/boot)

`POST /app/boot?label=loader` with the header `X-Confirm: loader` restarts the device into the loader for a manual upload:

```sh
curl -X POST -H 'X-Confirm: loader' 'http://<device-ip>/app/boot?label=loader'
```

It answers `{"ok":true,"tok":"<32 hex>"}`. Without the header, or with an `Origin` that is not this device, the answer is `403` and nothing happens (behind a reverse proxy the proxy has to pass `Host` on). The loader then serves its own API on the same address; every POST there needs the header `X-Ldr-Token: <tok>`:

| Loader request | Effect |
|---|---|
| `GET /status` | JSON state of the loader (version, variant, progress, error, last good build) |
| `POST /upload` | Body = app `.bin` |
| `POST /upload?t=fs` | Body = web files `-fs.bin` |
| `POST /retry` | The pending command again, else the last good release |
| `POST /last`, `POST /latest` | Install the last good release / the newest release (app + web files) |
| `POST /boot` | Start the app, even without web files |
| `POST /wifi` | `{"wifiSsid","wifiPass"}`, saves and restarts |

The token is dropped by a power cycle.

## Zigbee coordinator (/api/zigbee/*)

Used by the [Zigbee coordinator](zigbee.md) page. Main ones:

| Endpoint | Method | Description |
|---|---|---|
| `/api/zigbee/status` | GET | State, adapter, IEEE, channel, PAN, permit join, devices |
| `/api/zigbee/permit_join` | POST | `{"time":180}` (0 = stop) |
| `/api/zigbee/devices` | GET | All devices |
| `/api/zigbee/device?ieee=…` | GET | One device with endpoints, exposes, state, options |
| `/api/zigbee/device/set` | POST | `{"ieee":"…","ep":1,"values":{"status":"on"}}` |
| `/api/zigbee/device/rename`, `/remove`, `/reinterview` | POST | `{"ieee":"…",…}` (`remove` with `"force":true` = forget without leave) |
| `/api/zigbee/groups` | GET / POST | Groups and their members |
| `/api/zigbee/map` | GET / POST | Network map; POST starts a scan |
| `/api/zigbee/network` | GET | Saved network parameters (`?key=1` with the key) |
| `/api/zigbee/settings` | GET | Settings; saving goes through `POST /saveParams` with `pageId=13` |

Until the coordinator has started, all endpoints except `status` and `settings` answer `503`.

### Zigbee device OTA

Firmware update of a Zigbee end device or router (`/api/zbota/*`). `ieee` = 16 hex digits. One file at a time, stored in `/persist/zbota`.

| Endpoint | Method | Description |
|---|---|---|
| `/api/zbota/status?ieee=…` | GET | State of the device and of the stored file (version, match, progress, speed) |
| `/api/zbota/query?ieee=…` | POST | Ask the device for its current version |
| `/api/zbota/upload?ieee=…&off=N&total=N` | POST | Upload the file in parts (body = bytes at offset `off`); `409` wrong offset, `413` not enough space in `persist`, `423` an OTA is running |
| `/api/zbota/start?ieee=…[&force=1]` | POST | Start the update; `412` + reason when the file does not match the device (`force=1` overrides) |
| `/api/zbota/cancel?ieee=…` | POST | Stop the running update |
| `/api/zbota/tune?block=8..64&period=0..5000` | POST | Block size (bytes) and minimum pause between blocks (ms); both optional |
| `/api/zbota/keep`, `/api/zbota/delete` | POST | Keep the file after the update, or delete it |

## Radio firmware (/api/radiofw/*)

Flashing the radio (Zigbee / Thread) chip. All endpoints are behind the web login and the IP lists; POSTs need the header `X-Confirm: radio`.

| Request | Meaning |
|---|---|
| `GET /api/radiofw/status` | `{"state","uart","src","pass","pct","done","total","msg","check":{...},"chip","after":{"role","baud"}}`; `check` = result of the file check, `after` = role and baud after the flash; also pushed as SSE `radio_fw` |
| `POST /api/radiofw/upload?uart=N&pass=check\|write&kind=hex\|gbl\|bin&type=T&baud=B&force=0\|1[&crc=HEX]` | body = the file; `check` = dry run |
| `POST /api/radiofw/start?uart=N` | body `{"url","kind","type","baud","force"}`: the gateway downloads over HTTPS itself (needs free RAM) |
| `POST /api/radiofw/abort` | stop the running job |

`409` = another job runs or the UART is busy; `403` = header missing.

## Radio tools (/api/radioops/*, /api/radioscan/*)

Erase the radio's network memory, read or change its IEEE address, and scan channel energy. Behind the web login and the IP lists; destructive POSTs need a confirmation word in the JSON body.

| Request | Meaning |
|---|---|
| `GET /api/radioops/caps?uart=N` | what the radio on this UART supports |
| `GET /api/radioops/status` | state of the running operation |
| `POST /api/radioops/erase` | body `{"uart":0,"level":"full\|quick","confirm":"ERASE","clearDevices":false}`; optional `"ieee"` only in coordinator mode |
| `GET /api/radioops/ieee?uart=N` | read the IEEE address |
| `POST /api/radioops/ieee` | body `{"uart":0,"method":"nv\|mfg\|ccfg\|clear","ieee":"...","confirm":"IEEE"}`; permanent methods also need `again` and `confirm2` |
| `GET /api/radioscan/caps?uart=N`, `GET /api/radioscan/status` | scan support and state |
| `POST /api/radioscan/start` | body `{"uart":0,"mask":134215680,"duration":3,"repeat":1,"confirm":false}`; `mask` = channel bit mask |
| `POST /api/radioscan/abort` | stop the scan |

## Automations (/api/automation/*)

Rules of the on-gateway [automations](automations.md). Behind the web login and the IP lists.

| Request | Meaning |
|---|---|
| `GET /api/automation` | engine status |
| `GET /api/automation/rules` | read all rules |
| `POST /api/automation/rules` | replace all rules (JSON import) |
| `POST /api/automation/check` | validate a rule without saving |
| `POST /api/automation/run` | run a rule or action once |
| `POST /api/automation/rule` | switch one rule (body has `id`, `on`) |
| `POST /api/automation/cfg` | engine settings (`on`, `lat`, `lon`) |
| `POST /api/automation/safe` | safe mode (`off` leaves it) |
| `GET /api/automation/log` | recent rule log |

## Bluetooth (/api/ble/*)

Used by the Bluetooth page in the *Read sensors* mode ([Bluetooth](bluetooth-proxy.md#mqtt)). Web login applies.

| Endpoint | Method | Description |
|---|---|---|
| `/api/ble/status` | GET | State of the sensor reader |
| `/api/ble/devices` | GET | The added devices |
| `/api/ble/nearby` | GET | Devices heard nearby that are not added yet |
| `/api/ble/add`, `/api/ble/set`, `/api/ble/delete` | POST | Add, change or delete a device (JSON body) |

All formats and errors: [BLE_INTERFACES.md](https://github.com/xyzroe/xzg_ble_component/blob/main/docs/BLE_INTERFACES.md).

## Infrared (/api/ir/*)

Used by the [Infrared](infrared.md) page. Web login applies. Payloads and errors: [Infrared](infrared.md#code-format).

| Endpoint | Method | Description |
|---|---|---|
| `/api/ir/status` | GET | State, counters, limits; the `protocols` and `dataProtocols` lists |
| `/api/ir/presets` | GET | List of the presets without the timings |
| `/api/ir/preset?id=3` | GET | One preset; `/api/ir/preset?last=1` = the last learned or received code |
| `/api/ir/devices` | GET | List of the devices: `id`, `kind`, `name`, key ids |
| `/api/ir/device?id=31` | GET | One device with its keys |
| `/api/ir/ac_models` | GET | The air conditioner models known to this firmware |
| `/api/ir/settings` | GET | The IR settings |
| `/api/ir/export` | GET | One file with all codes (the presets), not the devices |
| `/api/ir/send` | POST | Send a code, the same payload as `<topic>/ir/send` |
| `/api/ir/<name>` | POST | The commands `run`, `learn`, `get`, `press`, `set`, `settings` (the same as `<topic>/ir/cmd/<name>`), and `save`, `rename`, `delete`, `dev_save`, `dev_delete`, `ac_identify` — codes and devices are changed only here or on the web page |

## Other endpoints

| Endpoint | Method | Description |
|---|---|---|
| `/events` | GET | Server-Sent Events stream (`root_update`) |
| `/log-stream` | GET | SSE stream of the network logs |
| `/backup` | GET | Download a settings backup |
| `/restore` | POST | Restore a settings backup |
| `/partinfo` | GET | Partition table: `app` (app0), `loader` (with `proto`), `parts` (label, type, subtype, offset, size) |
| `/coredump.bin` | GET | Download the core dump |
| `/coredump/erase` | POST | Erase the core dump |
| `/app/boot` | POST | Restart into the loader (see above) |
| `/generate_204`, `/hotspot-detect.html`, … | GET | Captive-portal probes, `302` to the portal |
| `/*` | GET | Static files from `/fs_data` (gzip fallback, no-cache); `/login` serves login.html, extensionless paths serve loader.html |
| `/*` | OPTIONS | CORS preflight: `Access-Control-Allow-Origin: *` |

## curl examples

```sh
# API with HTTP Basic (admin + password):
curl -u admin:PASSWORD "http://<device-ip>/api?action=1&param=root"

# Login form -> cookie, then use it:
curl -c cj.txt -d "username=admin&password=PASSWORD" http://<device-ip>/login
curl -b cj.txt "http://<device-ip>/api?action=0&page=5"

# Restart device / set coordinator baud / BSL pin high:
curl -u admin:PASSWORD "http://<device-ip>/api?action=8&cmd=3"
curl -u admin:PASSWORD "http://<device-ip>/api?action=8&cmd=18&uart=1&baud=115200"
curl -u admin:PASSWORD "http://<device-ip>/api?action=8&cmd=20&uart=1&pin=bsl&level=1"

# Save a settings page (urlencoded, pageId required):
curl -u admin:PASSWORD -d "pageId=3&uart1Baud=115200&uart1Mode=0" http://<device-ip>/saveParams

# File manager:
curl -u admin:PASSWORD "http://<device-ip>/fs/list?path=/fs_data/html"
curl -u admin:PASSWORD --data-binary @x.bin "http://<device-ip>/fs/put?path=/fs_data/x.bin"

# Web files upload (-fs.bin), device reboots:
curl -u admin:PASSWORD --data-binary @xzg-esp32-4mb-<tag>-fs.bin http://XZG-XXXX.local/update
```

`/fs/put` and `/update` need a `Content-Length` header (curl sends it automatically); the `saveParams` body must stay under 4096 bytes.

## Removed endpoints

Endpoints from the old wiki (earlier firmware) are gone; removed action/cmd numbers return `501`.

| Old endpoint | Status in this firmware |
|---|---|
| `action=4` GET_FILELIST | Use `GET /fs/list` |
| `action=5` GET_FILE (incl. `filename=configHw.json`) | Use `GET /fs/get` |
| `action=6` SEND_HEX | Not available in this firmware |
| `action=7` WIFICONNECTSTAT | Not available in this firmware |
| `action=9` GET_LOG | Not available in this firmware |
| `action=10` DEL_FILE | Use `POST /fs/del` |
| `action=11` FLASH_ZB | Use cmd 21/22 or the loader |
| cmds 7–12, 14 (ZB_FLASH, CLEAR_LOG, ESP_UPD_URL, ZB_CHK_FW, ZB_CHK_HW, ZB_LED_TOG, ZB_ERASE_NVRAM) | Not available in this firmware; update check/install is now cmd 21/22 |
| `/connect` (WebSocket), `/mt/*`, `/mdns`, `/gl`, port 8765 (XZG-MT bridge) | Removed in 20261228: `404`. Flash the radio from the UARTs page ([Radio firmware](serial-zigbee.md#radio-firmware)); the TCP serial bridge (6638/6639) is unchanged |
| param `bt` | Renamed to `ble` |
| params refreshLogs, zbFwVer, zbHwVer, espVer, wifiEnable, coordMode, all, vars, update_root | Not available in this firmware; use the current param set above |
