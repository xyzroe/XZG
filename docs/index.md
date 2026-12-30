---
template: home.html
description: XZG Firmware — Zigbee gateway firmware for ESP32 boards
---

XZG is **firmware for Zigbee gateways**, built on ESP-IDF for ESP32 and ESP32-S3 boards. It connects the serial Zigbee radio of a gateway to your network — or runs the whole Zigbee network on the device itself.

## What XZG can do

| Area | Highlights | Details |
|---|---|---|
| :material-zigbee: Zigbee | Transparent **serial bridge** for Zigbee2MQTT, ZHA and any other software — or a **local Zigbee coordinator** with device cards, network map, groups and OTA updates for end devices. **Radio tools**: channel energy scan, TX power, packet counters, NV erase, IEEE address | [UARTs & serial bridge](serial-zigbee.md), [Zigbee coordinator](zigbee.md) |
| :material-robot: Automations | Simple **when / if / do** rules run by the gateway itself, without Home Assistant or a broker | [Automations](automations.md) |
| :simple-homeassistant: Integrations | MQTT client with **Home Assistant discovery** and HOMEd support; **Bluetooth** (proxy and sensor reading) | [MQTT & Home Assistant](mqtt.md), [Bluetooth proxy](bluetooth-proxy.md) |
| :material-ethernet: Network | Ethernet **and** Wi-Fi at the same time, fallback access point with captive portal, mDNS, **WireGuard** VPN client | [Network](network.md), [VPN](VPN.md) |
| :material-chip: Hardware | **21 ready-made board profiles** with autodetect — and every pin (Ethernet PHY, UART, RST/BSL, button, LEDs) configurable in the web UI | [Supported hardware](hardware.md) |
| :material-wrench: Maintenance | Over-the-air updates from GitHub (optionally through a **GitHub mirror**) with a rescue **loader**, backup/restore, crash dumps, network logging, factory reset | [Update & recovery](update.md), [General](general.md), [Tools](tools.md) |
| :material-web: Web interface | Live dashboard, settings and device pages, 14 languages, light and dark theme, optional login and IP access lists | [Web interface](web-interface.md), [Security & access](security.md) |

!!! note
    Button, LEDs and network/USB switching depend on the board; unavailable options are hidden.

## Who it is for

- **Zigbee2MQTT / ZHA users:** move the coordinator from USB to the network — point your software at the serial bridge.
- **No server:** the local coordinator runs the Zigbee network on the gateway and publishes devices to MQTT with Home Assistant discovery.
- **Builders:** any ESP32 or ESP32-S3 board with a Zigbee radio — pick a preset or set your own pins on the Hardware page.

## Quick links

- :material-download: [Install — web installer](install.md) — flash from the browser
- :material-rocket-launch: [Quick start](quick-start.md) — from flashing to a working gateway
- :material-chip: [Supported hardware](hardware.md) and [Supported devices](features.md)
- :material-swap-horizontal: [Migrate from the old (Arduino) XZG firmware](migration.md)
- :material-translate: [Translate XZG](translate.md)
- :fontawesome-brands-github: [GitHub repository](https://github.com/xyzroe/XZG)
- :fontawesome-solid-paper-plane: [Telegram chat](https://t.me/xzg_fw) and :fontawesome-brands-discord: [Discord community](https://discord.gg/A5ge3cYRKW)

## Project status

Active development: an **ESP-IDF rewrite** of the Arduino-based XZG, with stable and nightly builds ([Builds & variants](builds.md)). Hardware-tested: `esp32-4mb`, `esp32s3-8mb`, `esp32-4mb-solo` (user report) and a clean install of `esp32-16mb`; the other variants are built but not tested ([Builds & variants](builds.md)).

XZG is developed, built and tested with AI assistance.
