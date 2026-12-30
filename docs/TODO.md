# Open items

Checked against `main` on 2026-12-30 (code search; UI items were not re-tested in a browser).

## Migration from the old firmware (user report, UZG-01)
- The migration took about 8 minutes (the release notes say about 3) and looked stalled: show progress, state a realistic time
- Zigbee2MQTT got "connection refused" after the update until it was restarted: find the cause or say so in the migration guide
- No way back to the old (Arduino) firmware from the web UI: say it explicitly in the guide and release notes (flashing over cable should still work, verify)

## Web UI
- "Select device config" on the System page does not work on UZG-01 (reported, not reproduced yet)
- Unfit for mobile screens; horizontal scroll at 375 px on `/vpn`, `/hardware`, `/tools`, `/logs`, `/debug`
- Dark mode glitches: numbers on the bars are hard to read
- Zigbee page is confusing: say that it is a built-in coordinator (like Zigbee2MQTT on a small chip), that it suits small networks only, and that an external Zigbee2MQTT / ZHA needs nothing set there
- No migration from an existing Zigbee2MQTT installation to the built-in coordinator
- No way to clear the stored web login/password (unchecking the login only disables it)
- Loader page and web installer not reviewed after the language rework; language screenshots not reviewed
- Machine translations await human review

## Network and security
- GitHub mirrors on a real device: check `gh-proxy.com` (GTS roots added in 20261230) and `kkgithub.com` (was unreachable in tests)
- CSP, CORS restrictions (the API sends `Access-Control-Allow-Origin: *`), login rate limiting, CSRF protection for `/login`
- Wi-Fi TX power setting: hardware check pending (8 dBm read back, RSSI drop, back to Default, backup); Ethernet to Wi-Fi failover at runtime

## Bluetooth
- The Bluetooth proxy slows the Zigbee network down noticeably (user report). It depends on the hardware (distance between the ESP and radio antennas): document it, check what coexistence tuning can do
- BLE proxy pairing is not tested on real peripherals

## Automations (rule engine; user scripts in Lua or Berry will not be done, see [#266](https://github.com/xyzroe/XZG/issues/266))
From the #266 plan, not implemented yet:
- HTTP(S) request action, with Telegram and Discord message templates and a separate store for tokens (not in logs, API or backup)
- Webhook trigger (today a rule can only be started with `POST /api/automation/run`)
- Triggers: device button, board and 1-Wire temperature
- More system actions (for example LEDs on/off)
- Trace in the editor: which trigger matched, which condition was false
- Block editor (Blockly) as an optional tool
- Commands to the gateway from Telegram (PSRAM boards)

## Issues
- [#253](https://github.com/xyzroe/XZG/issues/253) ESP32-SOLO-1: a user confirmed `esp32-4mb-solo` over USB on a UZG-01; migration bridge, MQTT and local coordinator on a single-core chip are untested
- [#226](https://github.com/xyzroe/XZG/issues/226) vendor logos and web UI style (waiting for vendors)

## Radio ([RADIO_SUPPORT_PLAN.md](mv/RADIO_SUPPORT_PLAN.md))
- Radio firmware URL stored on the gateway and an update check (upload and one-off URL flashing exist)
- Z-Wave probe (Spinel / CPC probes exist); radio info in mDNS (Home Assistant sensor exists); mDNS `_zigstar_gw`
- Not verified on real chips:
  - Z-Stack radio counters (the bench radio has none); the UI only notes that Z-Stack counts unicast sends
  - One-time IEEE writes (Silabs MFG token, TI CCFG secondary), owner ban; only NV methods are verified
  - Z-Stack network backup and restore (only EZSP was tested on hardware)
  - `unsupported` vs `has_network` priority with a network up
- Limits: local-mode IEEE `source` is unknown until a factory/CCFG read was done once in bridge mode; NCP firmware without the token library (ZB-GW03) cannot write the NV IEEE or do a full erase; on EZSP v13 the restored frame counter is rounded down to a 4096 step
- Optional stage 4: OCB import details, CCFG IEEE
- RFC 2217
- ZiGate adapter and built-in ESP32-H2 radio without an NCP
- Zigbee OTA Image Page Request: the component supports it (default off), the gateway has no switch

## Memory and size
- Remaining heap candidates: [HEAP.md](mv/HEAP.md)
- Flash size: silent asserts, unused mbedTLS options, WPA3/SAE-PK: [SIZE_ANALYSIS.md](mv/SIZE_ANALYSIS.md)

## Logs
- Ring buffer for early boot lines, HTTPS for the HTTP sink, debug/verbose levels
- UART traffic sniffer as a log sink; outbound UART mode
