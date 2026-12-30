# Open items

Checked against `main` on 2026-12-30 (code search; UI items were not re-tested in a browser).

## Web UI and device ([#307](https://github.com/xyzroe/XZG/issues/307))
- Horizontal scroll at 375 px on `/vpn`, `/hardware`, `/tools`, `/logs`, `/debug`
- GitHub mirror `gh-proxy.com` fails on the device (root GTS Root R4 missing from the certs partition)
- `kkgithub.com` mirror was unreachable during tests; re-check
- No way to clear the stored web login/password
- Loader page and web installer not reviewed after the language rework; language screenshots not reviewed
- Machine translations await human review

## Release notes to write
- A language chosen in the browser before is not migrated: select it once in Settings -> General
- Switching back to English also needs a download

## Security
- CSP, CORS restrictions, login rate limiting, CSRF protection for `/login`

## Issues
- [#266](https://github.com/xyzroe/XZG/issues/266) automations: the rule engine is merged (#291); Lua scripts (8/16 MB) are not done
- [#253](https://github.com/xyzroe/XZG/issues/253) ESP32-SOLO-1: the `esp32-4mb-solo` variant is built, untested on a real single-core chip
- [#226](https://github.com/xyzroe/XZG/issues/226) vendor logos and web UI style (waiting for vendors)

## Radio ([RADIO_SUPPORT_PLAN.md](mv/RADIO_SUPPORT_PLAN.md))
- Radio firmware URL stored on the gateway and an update check (upload and one-off URL flashing exist)
- Z-Wave probe (Spinel / CPC probes exist); radio info in mDNS (Home Assistant sensor exists); mDNS `_zigstar_gw`
- Radio tools follow-ups after #303 (stage 2 leftovers):
  - Z-Stack radio counters not checked with real devices (the bench radio has none); the UI only notes that Z-Stack counts unicast sends
  - One-time IEEE writes (Silabs MFG token, TI CCFG secondary) never tested on real chips (owner ban); only NV methods are verified
  - Local-mode IEEE `source` is unknown until a factory/CCFG read was done once in bridge mode
  - Silabs `.86` NV IEEE write / full erase unsupported by the NCP firmware (no token library); `unsupported` vs `has_network` priority not tested with a network up
- Radio stage 3 (in progress): network backup and restore in open-coordinator-backup format (see radio-scan PLAN2 section 6); stage 4 optional: OCB import details, CCFG IEEE
- RFC 2217
- ZiGate adapter and built-in ESP32-H2 radio without an NCP
- Zigbee OTA Image Page Request switch: no Zigbee OTA code in this repository, decide whether the item still applies

## Memory and size
- Remaining heap candidates: [HEAP.md](mv/HEAP.md)
- Flash size: silent asserts, unused mbedTLS options, WPA3/SAE-PK: [SIZE_ANALYSIS.md](mv/SIZE_ANALYSIS.md)

## Other
- Wi-Fi TX power setting; Ethernet to Wi-Fi failover at runtime
- Log: ring buffer for early boot lines, HTTPS for the HTTP sink, debug/verbose levels
- UART traffic sniffer as a log sink; outbound UART mode
- BLE proxy pairing is not tested on real peripherals
