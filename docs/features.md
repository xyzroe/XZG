XZG Firmware unifies the best innovations from previous Zigbee gateway projects into a single, comprehensive solution.

By focusing the community's efforts on enhancing one product, XZG aims to streamline development, thereby improving the features and efficiency of your Zigbee Gateways. 🌍

The firmware is built on **ESP-IDF** for ESP32-based Zigbee gateways and turns a serial Zigbee radio into a network device that works with Zigbee2MQTT, ZHA and other software, or runs its own Zigbee network as a local coordinator.

<div class="badges">
  <img src="https://img.shields.io/badge/Visual%20Studio%20Code-007ACC?logo=visualstudiocode&logoColor=fff&style=plastic" alt="Visual Studio Code Badge">
  <img src="https://img.shields.io/badge/npm-CB3837?logo=npm&logoColor=fff&style=plastic" alt="npm Badge">
  <img src="https://img.shields.io/badge/Espressif-E7352C?logo=espressif&logoColor=fff&style=plastic" alt="Espressif Badge">
  <img src="https://img.shields.io/badge/JSON-000?logo=json&logoColor=fff&style=plastic" alt="JSON Badge">
  <img src="https://img.shields.io/badge/gulp-CF4647?logo=gulp&logoColor=fff&style=plastic" alt="gulp Badge">
  <img src="https://img.shields.io/badge/GitHub%20Actions-2088FF?logo=githubactions&logoColor=fff&style=plastic" alt="GitHub Actions Badge">
</div>

## 🍓 Key features

### Zigbee radio and serial bridge

![UART and radio role settings](assets/images/wiki/uarts-page.png){ data-title="UART and radio role settings" }


| Feature | Description | Details |
| :-- | :-- | :-- |
| UART to TCP bridge | Transparent bridge, up to **two UARTs** (UART 1 on port 6638, UART 2 on port 6639 by default), up to 5 clients per port. Zigbee2MQTT and ZHA work unchanged. | [Serial & Zigbee](serial-zigbee.md) |
| Local Zigbee coordinator | The gateway runs its own Zigbee network (Z-Stack, EZSP, ZBOSS, ZiGate, ESP Zigbee radios): device cards and controls, network map, groups, OTA updates for Zigbee devices, MQTT with Home Assistant / HOMEd discovery. | [Zigbee coordinator](zigbee.md) |
| Radio roles | Per UART: **Raw** (plain bridge), **Z-Stack** (TI), **EZSP** (Silicon Labs) or **ZBOSS** (Espressif). | [Serial & Zigbee](serial-zigbee.md) |
| Radio control | Restart the radio, put it into bootloader (BSL) mode, router reconnect (Z-Stack), chip identification, manual RST/BSL pin control. | [Serial & Zigbee](serial-zigbee.md) |
| Zigbee mode | :material-lan: Network *or* :fontawesome-brands-usb: USB on boards that have a UART select pin; switch in the web UI or with the button. | [Serial & Zigbee](serial-zigbee.md), [Hardware & LEDs](hardware.md) |
| Radio firmware flashing | Flash the Zigbee chip from the browser with the XZG-MT tool, through the WebSocket bridge. | [XZG-MT bridge](mt-bridge.md) |
| Board autodetect | The board and radio type are detected on first start; can be re-run on the Hardware page. | [Hardware & LEDs](hardware.md) |

### Network

![Network page](assets/images/wiki/network-page.png){ data-title="Network page" }


| Feature | Description | Details |
| :-- | :-- | :-- |
| Ethernet and Wi-Fi | :material-ethernet: RJ45 *and* :material-wifi: Wi-Fi can be enabled together; Ethernet is the default route while the cable is connected. | [Network](network.md) |
| Access point | Fallback AP (192.168.4.1) when no wired or wireless connection comes up, with a captive portal. | [Network](network.md) |
| Static IP and custom DNS | DHCP or static settings per interface; DNS servers are used when DHCP is off. | [Network](network.md) |
| NTP client | :material-clock: Time synchronisation (needed for Night mode). | [Network](network.md) |
| mDNS | The device is reachable as `<device-id>.local` and announces the `_xzg._tcp` service. | [Network](network.md) |
| VPN | :simple-wireguard: WireGuard client. | [VPN](VPN.md) |

### Integrations

| Feature | Description | Details |
| :-- | :-- | :-- |
| MQTT client | :simple-mqtt: Publishes gateway state and accepts commands. | [MQTT & Home Assistant](mqtt.md) |
| Home Assistant discovery | MQTT auto discovery including a firmware update entity; HOMEd custom discovery is also supported. | [MQTT & Home Assistant](mqtt.md) |
| Bluetooth proxy | ESPHome-style Bluetooth LE proxy for Home Assistant. **Experimental**, ESP32 and ESP32-S3, off by default. | [Bluetooth proxy](bluetooth-proxy.md) |
| 1-Wire temperature | DS18B20 sensor support on boards with a 1-Wire pin. | [Hardware & LEDs](hardware.md) |
| HTTP API | Single `/api` endpoint plus event streams. | [HTTP API](http_api.md) |

### Web interface and security

![The dashboard](assets/images/wiki/dashboard.png){ data-title="The dashboard" }


| Feature | Description | Details |
| :-- | :-- | :-- |
| Web UI | Dashboard and settings pages, :material-run-fast: realtime updates without page refreshing. | [Web interface](web-interface.md) |
| Themes | 🌞 Light *or* Dark 🌑, chosen per browser. | [Web interface](web-interface.md) |
| Languages | 14 UI languages: 🇬🇧 🇺🇦 🇨🇳 🇪🇸 🇵🇹 🇷🇺 🇫🇷 🇩🇪 🇯🇵 🇹🇷 🇮🇹 🇵🇱 🇨🇿 🇭🇺. Most are partially translated; missing texts fall back to English. | [Web interface](web-interface.md) |
| Login and IP access lists | Web login (max 4 sessions) and whitelist/blacklist access control. | [Web interface](web-interface.md) |

### Maintenance and diagnostics

| Feature | Description | Details |
| :-- | :-- | :-- |
| Firmware update | Update from GitHub or upload a `.bin` through the loader. The permanent loader installs updates and restores the last good release when a new build keeps crashing. | [Tools & updates](tools.md) |
| Partitions, crash dump, file manager | Partition table, crash dumps and files on the Debug tab. | [Tools & updates](tools.md) |
| Backup and restore | Settings export/import as a JSON file. | [Tools & updates](tools.md) |
| Factory reset | Erases all settings: *Tools -> System -> Factory reset*, or hold the board button for 2 s while powering on. | [Tools & updates](tools.md) |
| Network logging | System log to UDP, TCP, HTTP, MQTT or a live view in the browser. | [Logs & debugging](logs.md) |

### Hardware

| Feature | Description | Details |
| :-- | :-- | :-- |
| Button | Click: LEDs off until reboot. Hold 3-5 s: switch Network/USB. Hold 5 s or more: radio bootloader (BSL). | [Hardware & LEDs](hardware.md) |
| LEDs | :material-led-on: Power and Mode LED. | [Hardware & LEDs](hardware.md) |
| Disable LEDs | :material-led-variant-off: Full disable and Night :material-weather-night: mode. | [Hardware & LEDs](hardware.md) |
| Custom hardware | Pins, Ethernet PHY and board name are editable on the Hardware page. | [Hardware & LEDs](hardware.md) |

### Project

| | |
| :-- | :-- |
| Code | XZG is developed, coded and tested in Ukraine 🇺🇦 |
| Build | :fontawesome-brands-github: All builds are published using GitHub Actions. |

!!! note
    Not every board has every feature: Network/USB switching, button and LEDs depend on the hardware, and unavailable options are hidden in the web interface.

## 🎮 Supported devices

| Device Name                                                 |       Button       |     ESP32 LEDs     | Remote Network / USB mode selection |      Ethernet      |
| :---------------------------------------------------------- | :----------------: | :----------------: | :---------------------------------: | :----------------: |
| SLS-classic | :white_check_mark: | :x: | :white_check_mark: | :x: |
| [UZG-01](https://uzg.zig-star.com) | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| SLZB-06 | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| [ZigStar LAN](https://zig-star.com/projects/zigbee-gw-lan/) | :x: | :x: | :white_check_mark: | :white_check_mark: |
| [LilyZig](https://zig-star.com/projects/zigstar-lilyzig/) | :white_check_mark: | :x: | :white_check_mark: | :white_check_mark: |
| [Olizig](https://zig-star.com/projects/zigstar-olizig/) | :white_check_mark: | :x: | :white_check_mark: | :white_check_mark: |
| China-GW | :x: | :x: | :white_check_mark: | :white_check_mark: |
| TubesZB-eth | :x: | :x: | :white_check_mark: | :white_check_mark: |
| TubesZB-eth_usb | :x: | :x: | :white_check_mark: | :white_check_mark: |
| TubesZB-poe | :x: | :x: | :white_check_mark: | :white_check_mark: |
| TubesZB-poe-2022 | :x: | :x: | :white_check_mark: | :white_check_mark: |
| TubesZB-poe-2023 | :x: | :x: | :white_check_mark: | :white_check_mark: |
| CZC-1.0 | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| HG POE Plus | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| WGNETZG | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| SmartAll ZgwMix | :x: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| ZG-806Z | :white_check_mark: | :white_check_mark: | :white_check_mark: | :x: |
| ZB-GW03-V1.2 | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| Sonoff Dongle-M | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: |
| T-ETH-Lite-ESP32 | :x: | :x: | :white_check_mark: | :white_check_mark: |
| ESP-Thread-BR-S3 | :white_check_mark: | :x: | :white_check_mark: | :white_check_mark: |

* Some devices do not support all features

The firmware ships with **21 board profiles**: 17 with a Z-Stack (TI) radio, 2 with an EZSP (Silicon Labs) radio, the ESP32-S3 based ESP-Thread-BR-S3 (ZBOSS) and the LilyGO T-ETH-Lite, from Zig-Star, SMLIGHT, TubesZB, cod.m, HamGeek, SmartAll and others (for example SLZB-06, UZG-01, CZC-1.0, ZigStar LAN, TubesZB, Sonoff Dongle-M and ZB-GW03-V1.2).

The full table with Ethernet PHY, radio protocol, button, LEDs and UART select per board is on the [Hardware & LEDs](hardware.md#supported-boards) page.

!!! tip "Custom device support"
    Any other ESP32 board can be described on the **Hardware** page of the web interface (Ethernet PHY, button, LEDs, UART pins). See [Hardware & LEDs](hardware.md).

    Please share your configuration with our community after testing. The most popular devices will be added. 🚀
