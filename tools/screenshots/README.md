# Screenshots for the wiki and README

Reproducible screenshots of the web UI, without a real board. Two pieces:

- `mock_device.mjs`: a fake XZG device. It serves `websrc/` like the firmware and answers the API, the SSE
  streams and the Zigbee API with **synthetic** data from `fixtures/`.
- `shoot.mjs`: the driver. It reads a spec, replays the `steps` of each entry in an isolated headless Chrome
  (Playwright, temporary profile; your normal Chrome is never touched), checks the page for real-looking
  addresses, crops and writes an optimised PNG.

## Setup (once, outside the repo)

```sh
npm i --prefix ~/.cache/xzg-shots playwright
# Linux / macOS 14+: let Playwright download its Chromium.
npx --prefix ~/.cache/xzg-shots playwright install chromium
# macOS 13: Playwright ships no Chromium build there. shoot.mjs then uses the installed Google Chrome
# (still headless with a temporary profile). Override the binary with XZG_SHOTS_CHROME=/path/to/chrome.
```

Optional: `oxipng` or `pngquant` on PATH. Without them, Pillow (`python3 -m pip install --user pillow`)
reduces the colours of images over 120 KB.

## Run

```sh
# every entry -> <out>/<name>.png (the mock device is started on port 3100 if none is running)
node tools/screenshots/shoot.mjs --spec tools/screenshots/screenshots.steps.yml --out /tmp/wiki-shots

# some entries, another theme, keep going after a failure, save a .fail.png for failed entries
node tools/screenshots/shoot.mjs --only dashboard,zigbee-devices --theme dark --keep-going --debug --out /tmp/x

# only the address scan, no images (exit code 1 on any non-synthetic IP / MAC / IEEE)
node tools/screenshots/shoot.mjs --check

# the mock alone, to look around in a browser: http://localhost:3100/?mock=olizig,leds
node tools/screenshots/mock_device.mjs 3100
```

For the wiki, copy the PNGs to `docs/assets/images/wiki/` of the wiki branch.

## Spec and steps

`screenshots.steps.yml` is a copy of the wiki spec (`docs/screenshots.yml` on the wiki branch) with three more fields
per entry. Each entry is one JSON object per line (also valid YAML); lines starting with `#` are comments.

| field   | meaning |
|---------|---------|
| `mock`  | profile names from `fixtures/profiles.json` (comma list), applied to every `open` |
| `steps` | list of actions, see below |
| `shot`  | `{"full": true}` = the window (the whole page when the viewport height is `full-page`); `{"sel": "css"}`; `{"card": "Header text", "nth": 0, "prefix": false}`; `{"cards": ["A", "B"]}` = union box; `pad` in px |
| `mobile`, `scale` | phone emulation (touch, deviceScaleFactor 2) and an explicit deviceScaleFactor |

Viewport `1280x900` sets the window; `1280xfull-page` = width 1280, image height = page height.
Entries with `status: static` or without `steps` are skipped.

Steps (one key per object):

| step | example |
|------|---------|
| `open` | `{"open": "/zigbee"}`; optional `"mock": "zigbee-one"` overrides the entry profiles |
| `click` / `clickText` | `{"click": "[data-zbtab=map]"}`, `{"clickText": "Device", "exact": true}` |
| `hover`, `scroll` | `{"hover": ".dz-card.dz-sys"}` |
| `fill`, `select`, `check` | `{"fill": "#zbSearch", "value": "plug"}`, `{"select": "#apMode", "value": "1"}`, `{"check": "#wifiEnbl", "on": true}` |
| `wait`, `waitText`, `waitCount` | `{"wait": "#zbDlg[open]"}`, `{"waitText": "Neighbor WiFi 12"}`, `{"waitCount": ".zc", "value": 12}` |
| `sleep`, `settle` | `{"sleep": 800}` |
| `eval`, `style`, `press` | `{"eval": "window.scrollTo(0, 0)"}`, `{"style": ".x{display:none}"}`, `{"press": "Escape"}` |

Every page gets: animations and transitions off, no caret, no toasts or tooltips, mouse at 0,0, clock fixed at
2026-12-24 18:16:47 (Europe/Berlin), English, theme from the entry or `--theme`.

### Add a shot

1. Add the entry to the wiki spec (the wiki owns names and texts).
2. Add the same line to `screenshots.steps.yml` with `steps` and `shot` (and `mock` if it needs other data).
3. If the data is missing, add it to `make_fixtures.py` (a value in the base data or a new profile), then run
   `python3 tools/screenshots/make_fixtures.py`. Do not edit `fixtures/*.json` by hand.
4. `node tools/screenshots/shoot.mjs --only <name> --debug --out /tmp/x` and look at the image.

## Synthetic data

All data comes from `make_fixtures.py`: device XZG-1A2B, ESP-Thread-BR-S3 (esp32s3-8mb), firmware
`20261224 (1a2b3c4)`, LAN 192.168.1.50, MQTT 192.168.1.10, WireGuard 10.100.0.2 / vpn.example.com, MACs
`AA:BB:CC:..`, Zigbee network with 12 devices (mains / battery, one offline, low battery, OTA on ZigUSB_C6),
group "Living room", 20 BLE adverts, 16 log lines, 8 MB partition table, file manager tree.

Profiles: `olizig` (ESP32 + LAN8720 board), `leds`, `acl`, `wifi`, `serial` (UART 1 as a network bridge),
`statusbar`, `allicons`, `update`, `coredump`, `zigbee-one` (only ZigUSB_C6), `radiofw` (a CC2652P7 on UART 2 for the
Radio firmware card), `loader` (the loader page `tools/bridge/web/loader.html` with a synthetic `/status`),
`selftest-leak` (must fail the check). Automation rules are in `fixtures/automations.json`. IR, Bluetooth, automation and radio data come from
`tools/web/mocks/` (ir, ble, automation, radiofw, radioops, radioscan).

The address scan allows only: 192.168.1.0/24, 10.0.0.x, 10.100.0.x, 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24,
0.0.0.0, 255.255.255.x, 1.1.1.1, 8.8.8.8, 8.8.4.4, 127.0.0.1; MACs `AA:BB:CC:..` / `02:..`; IEEE `aabbcc..` /
`00124b000102..`. It reads the page text and the values of inputs, not the pixels.

Test of the check: `--spec` with an entry that uses `"mock": "selftest-leak"` must exit with code 1.

## Not covered yet

- `migration-bridge-status`: the bridge pages (`tools/bridge/web/`) need a `/status` state machine in the mock
  and four panels side by side.
- Zigbee device pictures come from zigbee2mqtt.io (online). Offline, the cards show icons.
- Writes (`/saveParams`, commands, uploads) answer "ok" and change nothing, except the Zigbee mock, which keeps state
  until the mock restarts.
