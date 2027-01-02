# Open items

Checked against `main` on 2027-01-02 (`a5b6d270`, after the PRs of that day; only the items named there were re-tested).

## Migration from the old firmware (user report, UZG-01)
- The migration looks stalled: show progress (the realistic time is now in the guide, #403)
- [#367](https://github.com/xyzroe/XZG/issues/367) HG-Plus (4 MB, no PSRAM): the migration took over 15 minutes
- Zigbee2MQTT got "connection refused" after the update until it was restarted: the guide says to restart it (#403), the cause is not proven

## Web UI
- Modules card and side menu after #382/#383: re-checked on the mock only (#408), not on a device
- IR receiver flash on the dashboard (#400) not tested on hardware (only the send flash)
- `bootstrap.min.css` was trimmed by hand (#400) to fit the 4 MB web FS (about 20 KB spare): repeat the trim on a Bootstrap update
- No migration from an existing Zigbee2MQTT installation to the built-in coordinator
- Loader page and web installer not reviewed after the language rework; language screenshots not reviewed
- Machine translations await human review

## Network and security
- CORS: `Access-Control-Allow-Origin: *` and `OPTIONS /*` are to be removed (#439); framing of the UI (Home Assistant panel) stays open
- Idea (#439, owner: not now): require the `X-XZG: 1` header on the state-changing `/api` GET commands (`action=8` restart, factory reset, radio reset, board change, update install; also `/logout`), as `/api/automation/*` already does. A plain curl would then need `-H 'X-XZG: 1'`; the UI would send it through one default header
- Login (#412): the global block and the IPv6 /64 buckets were tested with curl and link-local addresses only; the /64 case has no hardware test (no global IPv6 on the test LAN)
- Login (#409) not tested with a real Home Assistant or XZG-MT (only curl)
- GitHub mirrors on a real device: `kkgithub.com` is still unreachable in tests (2026-12-30: manifest 404, `raw.kkgithub.com` no connection); `gh-proxy.com` verified
- Ethernet to Wi-Fi failover at runtime

## Bluetooth
- [#367](https://github.com/xyzroe/XZG/issues/367) planned fixes, on hold (owner, 2027-01-02), causes found by code reading, not confirmed on the device:
  - LAN stuck at 10 Mbit/s: the LAN8720 driver (espressif/lan87xx 1.1.0) reads the speed register at link up without waiting for auto-negotiation to finish. In `main/eth.c`: report the link only after auto-negotiation is done, restart Ethernet once on a PHY/MAC speed mismatch, log the PHY registers once. Optionally report upstream (esp-eth-drivers)
  - BLE mode the build cannot run: still mapped to off without a message (kept on purpose in #430; write errors, the 500 answer and the one General request are done in #431)
- [#367](https://github.com/xyzroe/XZG/issues/367) HG NonPOE Plus (user report, 2027-01-02, release 20270102): Ethernet links at 10 Mbit/s without Bluetooth, also after a cold start and on another switch port. Collect board information (PHY, clock, power pin, revisions), compare with the board entry
- [#367](https://github.com/xyzroe/XZG/issues/367) same board: Bluetooth cannot be switched on, the mode is still off after the restart; not reproduced
- Wi-Fi next to Zigbee on one gateway: say in the docs (and maybe the UI) that Wi-Fi is a fallback, not meant to stay on with Zigbee (2.4 GHz, and it takes a good part of the heap; not measured on this board)
- BLE proxy pairing is not tested on real peripherals
- [#367](https://github.com/xyzroe/XZG/issues/367) HG-Plus (4 MB, no PSRAM): with the BLE proxy on, the page says there is not enough free memory for Bluetooth, the CC2652P7 is no longer shown as detected and Ethernet drops to 10 Mbit/s (Zigbee keeps working); in sensor (parser) mode the radio is shown again. Not reproduced yet
  - 2027-01-02 ([#371](https://github.com/xyzroe/XZG/issues/371)): not reproduced yet. .87 (Olizig, 4 MB, no PSRAM, CC2652, Ethernet) on 17a4ba5 with the bridge + MQTT + BLE proxy shows the radio (`valid`, znp, fw 20261207) and Ethernet at 100 Mbit. Release 20261230 with the local coordinator + proxy, as in the report, was not tested. A likely factor for "not enough memory" was the board table parse, fixed in #386
- Heap dips under heavy web load, board without PSRAM, bridge + MQTT + BLE (#371, 2027-01-02, after #386 and ble v0.5.0): idle `espHeapMin` 19 KB (proxy) / 27 KB (8 sensors); with 1 client re-loading every page nonstop (about 14 requests/s) + 1 SSE stream it drops to 2-7 KB (block 6-8), with 3 such clients to 1 KB (block 9). No errors or reboots. Heap trace: at the low point the web server holds a 4 KB send chunk, a 4 KB stdio buffer of the open file and 5 KB of lazy IR task stack, and lwIP holds 6 x 1.5 KB TCP segments. The ETag and unbuffered file reads are merged (#391); re-measure.
- Zigbee local coordinator + Bluetooth on a board without PSRAM: measure again after #386 and ble v0.5.0 (17a4ba5: Zigbee 24 + rules 16 + BLE 16 failed with `espHeapMin` 0 and web errors)
- Leaks: all #371 runs were short (2-5 min, 30 min for the target). Long soaks are still to do

## Automations (rule engine; user scripts in Lua or Berry will not be done, see [#266](https://github.com/xyzroe/XZG/issues/266))
From the #266 plan, not implemented yet:
- HTTP(S) request action, with Telegram and Discord message templates and a separate store for tokens (not in logs, API or backup)
- Webhook trigger (today a rule can only be started with `POST /api/automation/run`)
- Hardware check by hand of the gateway device (`gw`, [#357](https://github.com/xyzroe/XZG/issues/357), merged in #358 / #354): live Ethernet cable and VPN changes, real 1-Wire temperature, the trace badges in a browser (owner)
- Rule compile heap peak (xzg_automation_component#9, fixed in v0.5.1, pinned in #368: host peak 31.3 -> 13.3 KB for 16 rules): hardware test on a 4 MB board without PSRAM with MQTT on is pending
- Block editor (Blockly) as an optional tool
- Commands to the gateway from Telegram (PSRAM boards)

## Issues
- [#253](https://github.com/xyzroe/XZG/issues/253) ESP32-SOLO-1: a user confirmed `esp32-4mb-solo` over USB on a UZG-01; migration bridge, MQTT and local coordinator on a single-core chip are untested
- [#226](https://github.com/xyzroe/XZG/issues/226) vendor logos and web UI style (waiting for vendors)

## Radio ([RADIO_SUPPORT_PLAN.md](mv/RADIO_SUPPORT_PLAN.md))
- Radio firmware URL stored on the gateway and an update check (upload and one-off URL flashing exist)
- Z-Wave probe (Spinel / CPC probes exist); radio info in mDNS (Home Assistant sensor exists); mDNS `_zigstar_gw`
- Not verified on real chips:
  - One-time IEEE writes (Silabs MFG token, TI CCFG secondary), owner ban; only NV methods are verified
- Limits: local-mode IEEE `source` is unknown until a factory/CCFG read was done once in bridge mode; NCP firmware without the token library (ZB-GW03) cannot write the NV IEEE or do a full erase; on EZSP v13 the restored frame counter is rounded down to a 4096 step
- Optional stage 4: OCB import details, CCFG IEEE
- RFC 2217
- ZiGate adapter and built-in ESP32-H2 radio without an NCP
- Zigbee OTA Image Page Request: the component supports it (default off), the gateway has no switch

## Memory and size
- Memory work ([#371](https://github.com/xyzroe/XZG/issues/371)): the warning (#375), the BLE heap fixes (#386, ble v0.5.0) and the limits docs (#390) are done. Open: the items above; the web-load fix (ETag, #391) is merged, the heap under web load was not re-measured for the BLE combinations. WP2 (Wi-Fi RX buffers) and WP8 (kit follow-ups) are not planned
- Inswift ETH-52P and ETH-MG board entries (#385, #388) are not tested on hardware; which LED is LED 1 / 2 / 3 (green 14 / blue 2 / red 4, from #388) and the ETH-MG radio role are assumptions
- LEDs (#420): GPIO of the third LED of the Sonoff dongles unknown; brightness / mixed colours (PWM, byte 3 of `ledCfg` is reserved) and an addressable LED (blob version 2) not done; no MQTT/HA entity and no automation action for Find device. Boards with the UART select mux (UZG-01, SLZB-06, CZC-1.0, HG POE Plus, WGNETZG) not tested on hardware with the pin always held at "radio on the ESP"
- Loader: an interrupted update is now repaired on the next boot (#374, tested on .87). Still open: a loader damaged later, after a successful update of the same build, is not repaired, because `PARTS_DONE` (`main/fwupdate.c`) counts a later failed write as 3 failed tries. Needs its own issue
- ESP32 4 MB without PSRAM, all modules on: the lowest free heap falls to a few KB. Measured on .87 (Olizig) before v0.5.1: Zigbee + BLE parser + automations 13 KB (largest block 21-25 KB, also with 16 rules); plus IR send 3 KB; BLE proxy + Zigbee + 16 rules 4-7 KB during the #363 test. Not re-measured with automation component v0.5.1. Needs a decision: a cheaper combination, a warning in the UI, or documented limits
- Update check and language download need 32 KB free and an 18 KB block (`main/fwupdate.c`, `main/i18n_dl.c`); with the module combination above the block stays below that (see #327 / #331)
- Remaining heap candidates: [HEAP.md](mv/HEAP.md); capacity estimates in [capacity](capacity/README.md) (Russian, 2026-12-28, before the IR and automation changes)
- Flash size: silent asserts, unused mbedTLS options, WPA3/SAE-PK: [SIZE_ANALYSIS.md](mv/SIZE_ANALYSIS.md)

## Logs
- Ring buffer for early boot lines, HTTPS for the HTTP sink, debug/verbose levels
- UART traffic sniffer as a log sink; outbound UART mode
