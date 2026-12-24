# Web installer tests (docs/install.md, installer.js, installer-detect.js)

`installer-detect.js` holds the pure logic (board detection with esptool-js, variant choice, device ID, boot log parser) and is
used unchanged by the page and by these tests.

| Test | Needs | What it proves |
|---|---|---|
| `node parse_test.mjs` | nothing | parser on boot logs captured from real boards (`fixtures/`, IPs mapped to 192.0.2.x), Wi-Fi/AP lines, variant mapping, device ID |
| `node detect_hw.mjs <port>` | board on USB | esptool-js 0.7.1 (the same library the page loads) on a real board through `webserial-node.mjs` (Web Serial API on node-serialport): chip, flash id, eFuse PSRAM, MAC, installed partition table -> variant. Read-only, board is hard-reset afterwards |
| `python capture_boot.py <port> 25 out.log` + `node parse_log.mjs out.log` | board on USB | RTS reset (the page's sequence) + boot log -> IP / device ID / mDNS. Read-only |
| `python3 make_fixture.py <main checkout> <site>/installer` + `node page_test.mjs <url>/install/?installer=<url>/installer/ [screens]` | built site (`mkdocs build`), static server, headless Chrome with `--remote-debugging-port=9333 --user-data-dir=<tmp>` | page logic against a `webinstall.py snapshot` fixture: release list, detected/overridden variant, manifest URL, blob manifest with rebased parts, legacy release, device links, AP message, no-Web-Serial message, mobile layout, no JS errors |

Setup: `npm i esptool-js@0.7.1 serialport@12` in this folder (ignored). `?installer=` (and the old `?index=`) is honoured only on
localhost. The fixture images are synthetic: never flash them.

Results 2026-12-24: ESP32 Olizig (CH340) -> ESP32-D0WD-V3, flash id 0x16405e = 4 MB, no PSRAM, table 4 MB, `esp32-4mb`,
XZG-4F17; ESP32-S3 (USB-Serial-JTAG) -> QFN56 v0.2, 0x174068 = 8 MB, PSRAM 2 MB quad (not octal), table 8 MB, `esp32s3-8mb`,
XZG-89F7. Boot logs: Ethernet IP, device ID and mDNS name parsed on both, equal to `ethIp` of the device API.

Known: node-serialport 12 on macOS delivered no bytes after a plain RTS/DTR reset (esptool-js sync worked), so the boot log
capture uses pyserial; the browser uses Web Serial, not node-serialport.
