# Open items

## Issues
- [#266](https://github.com/xyzroe/XZG/issues/266) automations: user scripts / block rules
- [#253](https://github.com/xyzroe/XZG/issues/253) ESP32-SOLO-1 support, needs testing
- [#252](https://github.com/xyzroe/XZG/issues/252) on-device BLE to MQTT parser
- [#249](https://github.com/xyzroe/XZG/issues/249) infrared / RF proxy
- [#226](https://github.com/xyzroe/XZG/issues/226) vendor logos and web UI style
- [#102](https://github.com/xyzroe/XZG/issues/102) IPv6

## Radio ([RADIO_SUPPORT_PLAN.md](mv/RADIO_SUPPORT_PLAN.md))
- Flash radio firmware from a URL or file on the gateway; store XZG-MT locally
- Spinel / CPC / Z-Wave probes; radio info in mDNS and Home Assistant; mDNS `_zigstar_gw`
- Radio firmware update check; RFC 2217
- ZiGate adapter and built-in ESP32-H2 radio without an NCP

## Zigbee OTA
- Image Page Request switch `page=0|1` in `/api/zbota/tune` (XZG_esp-idf `9883d73`; the component v0.7.2 already has it)

## Memory and size
- Remaining heap candidates: [HEAP.md](mv/HEAP.md)
- Flash size: silent asserts, unused mbedTLS options, WPA3/SAE-PK: [SIZE_ANALYSIS.md](mv/SIZE_ANALYSIS.md)

## Other
- Wi-Fi TX power setting; Ethernet to Wi-Fi failover at runtime
- Log: ring buffer for early boot lines, HTTPS for the HTTP sink, debug/verbose levels
- UART traffic sniffer as a log sink; outbound UART mode
- BLE proxy pairing is not tested on real peripherals
- Web UI: duplicate "MISC" heading and one row per pin on the Hardware page
