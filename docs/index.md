---
template: home.html
description: XZG Firmware — Zigbee gateway firmware for ESP32 boards
---

XZG is **firmware for Zigbee gateways**, built on ESP-IDF for ESP32 and ESP32-S3 boards. It connects the serial Zigbee radio of a gateway to your network — or runs the whole Zigbee network on the device itself.

## What XZG can do

| Area | Highlights | Details |
|---|---|---|
| :material-zigbee: Zigbee | Transparent **serial bridge** for Zigbee2MQTT, ZHA and any other software — or a **local Zigbee coordinator** with device cards, network map, groups and OTA updates for end devices | [UARTs & serial bridge](serial-zigbee.md), [Zigbee coordinator](zigbee.md) |
| :simple-homeassistant: Integrations | MQTT client with **Home Assistant discovery** and HOMEd support; ESPHome-style **Bluetooth LE proxy** (experimental) | [MQTT & Home Assistant](mqtt.md), [Bluetooth proxy](bluetooth-proxy.md) |
| :material-ethernet: Network | Ethernet **and** Wi-Fi at the same time, fallback access point with captive portal, mDNS, **WireGuard** VPN client | [Network](network.md), [VPN](VPN.md) |
| :material-chip: Hardware | **21 ready-made board profiles** with autodetect — and every pin (Ethernet PHY, UART, RST/BSL, button, LEDs) configurable in the web UI | [Supported hardware](hardware.md) |
| :material-wrench: Maintenance | Over-the-air updates from GitHub with a rescue **loader**, backup/restore, crash dumps, network logging, factory reset | [Update & recovery](update.md), [Tools](tools.md) |
| :material-web: Web interface | Live dashboard, settings and device pages, 14 languages, light and dark theme, optional login and IP access lists | [Web interface](web-interface.md), [Security & access](security.md) |

!!! note
    Not every board has every feature: network/USB switching, button and LEDs depend on the hardware, and unavailable options are hidden in the web interface.

## Who it is for

- **Zigbee2MQTT, ZHA and Home Assistant users** who want the coordinator off a USB stick and onto the network: flash XZG and point your software at the serial bridge — everything else keeps working as before.
- **Users without a server:** the local coordinator runs the Zigbee network on the gateway itself, pairs devices and publishes them to MQTT with Home Assistant discovery.
- **Builders and tinkerers:** any ESP32 or ESP32-S3 board with a Zigbee radio can become a gateway — pick a ready preset or describe your own pins on the Hardware page.

## Quick links

- :material-download: [Install — web installer](install.md) — flash from the browser
- :material-rocket-launch: [Quick start](quick-start.md) — from flashing to a working gateway
- :material-chip: [Supported hardware](hardware.md) and [Supported devices](features.md)
- :material-swap-horizontal: [Migrate from the old (Arduino) XZG firmware](migration.md)
- :material-translate: [Translate XZG](translate.md)
- :fontawesome-brands-github: [GitHub repository](https://github.com/xyzroe/XZG)
- :fontawesome-solid-paper-plane: [Telegram chat](https://t.me/xzg_fw) and :fontawesome-brands-discord: [Discord community](https://discord.gg/A5ge3cYRKW)

## Project status

XZG is in active development. The current firmware is an **ESP-IDF rewrite** of the earlier Arduino-based XZG, with stable releases and nightly builds — see [Builds & variants](builds.md). Hardware-tested today: ESP32 4 MB and ESP32-S3 8 MB boards, including updates and migration; other flash sizes are built but not yet verified on hardware.

XZG is developed, built and tested with AI assistance.

!!! tip "Help translate the web UI"
    The interface speaks 14 languages, but most are only partially translated. Improving yours — or adding a new one — takes minutes on [Weblate](https://hosted.weblate.org/engage/xzg-fw/) and needs no coding. See [Translate XZG](translate.md).
