# Web installer tests (docs/install.md, installer.js, installer-detect.js)

The page flashes with [esptool-js](https://github.com/espressif/esptool-js) 0.8.0 directly (one serial port, chosen once; no
ESP Web Tools). `installer-detect.js` holds the logic shared by the page and these tests: connect (retry at 115200, 2 KB RAM
blocks on USB-Serial-JTAG), detection (stock esptool-js + a fallback name/PSRAM for ESP32 package 7 = ESP32-D0WDR2-V3, per
Python esptool), variant choice/check, install (MD5-verified), boot log parser.

| Test | Needs | What it proves |
|---|---|---|
| `node parse_test.mjs` | nothing | boot-log parser on real captures (`fixtures/`), variant mapping, device ID |
| `node detect_hw.mjs <port>` | board on USB | the page's `connect()` + `detect()` on a real board through `webserial-node.mjs` (Web Serial API on node-serialport). Read-only |
| `node flash_hw.mjs <port> <tag> [--erase] [--variant v]` | board on USB, **writes the flash** | the page's `connect()` + `detect()` + `checkVariant()` + `install()` with the released images of the `installer` branch; refuses images that do not fit |
| `python3 capture_boot.py <port> 45 out.log` + `node parse_log.mjs out.log` | board on USB | RTS reset (the page's sequence) + boot log -> IP / device ID / mDNS. Read-only |
| `node page_test.mjs <url>/install/ [screens]` | built site (`mkdocs build` + static server), headless Chrome `--remote-debugging-port=9334 --user-data-dir=<tmp>` | page logic with the real release index and the detection results below: no preselection without a certain detection, refusals, Install/keep-settings enabling, device links, no-Web-Serial state, no layout shift, no overflow at 360 px, no JS errors; screenshots light/dark/mobile |

Setup: `npm i --no-save esptool-js@0.8.0 serialport@12` in this folder (ignored). `?installer=<base>` (local snapshot, see
`make_fixture.py`; synthetic images, never flash them) is honoured only on localhost.

## Results 2026-12-24 (esptool-js 0.8.0, Node, release 20261224)

| Port | Board | Detected | Variant | Flash test |
|---|---|---|---|---|
| CH340 | Olizig | ESP32-D0WD-V3, 4 MB, no PSRAM, table 4 MB, XZG-4F17 | `esp32-4mb` | written without erase (settings kept), MD5 ok, boots, Ethernet IP from the boot log |
| CP2102 | SONOFF Dongle Max | ESP32-D0WDR2-V3 (esptool-js: "Unknown ESP32"), 16 MB, PSRAM 2 MB, XZG-409B | `esp32-16mb` | clean install (erase all), MD5 ok, boots, Ethernet IP from the boot log |
| USB-Serial-JTAG | ESP32-S3 | QFN56 v0.2, 8 MB, PSRAM 2 MB quad, table 8 MB, XZG-89F7 | `esp32s3-8mb` | written without erase, MD5 ok, 30 s, boots, Ethernet IP from the boot log |
| CH340, UART cut | T-ETH-Lite | no answer after 2 attempts (6 s) -> "No ESP answered on this port" | — | never flashed |

Found: esptool-js names ESP32 package 7 "Unknown ESP32" and misses its PSRAM; on the S3 the stub upload in 6 KB RAM blocks
stalled 30 s (2 KB: 1.7 s) and the first 16 KB flash block hung for good (2 KB blocks: whole release in 30 s). Over the
UART bridges node-serialport wrote slowly (3.2 MB in 5 min on CH340 at 460800); Chrome may be faster, not measured. Not proven here: the native Chrome port picker and Chrome's Web Serial timing (this host could not
show a Chrome window); the owner checks that by hand.
