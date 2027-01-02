<div align="center">

<a href="https://xzg.xyzroe.cc"><img src="docs/assets/banner.svg" alt="XZG - Zigbee and serial gateway firmware" width="100%"></a>

<br>

<a href="https://github.com/xyzroe/XZG/releases/latest"><img src="https://img.shields.io/github/v/release/xyzroe/XZG" alt="Latest release"></a>
<a href="https://github.com/xyzroe/XZG/actions/workflows/release.yml"><img src="https://img.shields.io/github/actions/workflow/status/xyzroe/XZG/release.yml?label=release%20build" alt="Release build status"></a>
<a href="https://github.com/xyzroe/XZG/releases"><img src="https://img.shields.io/github/downloads/xyzroe/XZG/total.svg" alt="Downloads"></a>
<a href="https://github.com/xyzroe/XZG/issues"><img src="https://img.shields.io/github/issues/xyzroe/XZG" alt="Issues"></a>
<a href="https://github.com/xyzroe/XZG/stargazers"><img src="https://img.shields.io/github/stars/xyzroe/XZG" alt="Stars"></a>
<a href="LICENSE"><img src="https://img.shields.io/github/license/xyzroe/XZG.svg" alt="License: GPL-3.0"></a>
<br>
<a href="https://xzg.xyzroe.cc"><img src="https://img.shields.io/badge/docs-wiki-blue" alt="Wiki"></a>
<a href="https://hosted.weblate.org/engage/xzg-fw/"><img src="https://hosted.weblate.org/widget/xzg-fw/web/svg-badge.svg" alt="Translation status"></a>
<a href="https://t.me/xzg_fw"><img src="https://img.shields.io/badge/Telegram-xzg__fw-26A5E4?logo=telegram&logoColor=white" alt="Telegram"></a>

<br><br>

XZG unifies the best ideas of earlier Zigbee gateway projects in one firmware.<br>
It turns an ESP32 / ESP32-S3 gateway into a network Zigbee coordinator, a serial-to-network bridge<br>
and a Home Assistant device, with a web UI, safe updates and an easy way back from a bad build. 🌍

<br>

**[Install](https://xzg.xyzroe.cc/install/)** · **[Wiki](https://xzg.xyzroe.cc)** · **[Releases](https://github.com/xyzroe/XZG/releases)** · **[Telegram](https://t.me/xzg_fw)**

</div>

> [!NOTE]
> This is the **new XZG**, rewritten from scratch on **ESP-IDF v6.1** in plain C (first release `20261224`).
> The previous Arduino / PlatformIO firmware is kept read-only in the [`legacy`](https://github.com/xyzroe/XZG/tree/legacy) branch.
> Devices running legacy XZG can move to the new firmware over the network, see [Migration from legacy XZG](#-migration-from-legacy-xzg).

## 🍓 Firmware features

| | Feature | What it does |
| :-: | :-- | :-- |
| 🐝 | **Local Zigbee coordinator** | The gateway runs its own Zigbee network with a Z-Stack (TI), EZSP (Silicon Labs) or ZBOSS (Espressif) radio: device cards and controls, network map, groups, OTA for Zigbee devices. |
| 🔌 | **UART to TCP bridge** | Transparent serial-to-network bridge for up to two UARTs (ports 6638 / 6639 by default), so Zigbee2MQTT and ZHA work unchanged. Per-UART radio role: Raw, Z-Stack, EZSP or ZBOSS. |
| 🛠️ | **Radio control and flashing** | Radio restart, bootloader (BSL) mode, chip identification, manual RST/BSL pins; flash new radio firmware from the web UI (TI `.hex`, Silicon Labs `.gbl`, ESP32-H2 / C6 `.bin`; from the XZG-MT repository, a link or a file), [docs/RADIO_FIRMWARE.md](docs/RADIO_FIRMWARE.md). |
| 🌐 | **Ethernet and Wi-Fi** | RJ45 (LAN8720, IP101, RTL8201, DP83848, KSZ80xx; W5500 over SPI on ESP32-S3) and Wi-Fi together, fallback access point with captive portal, static IP, NTP, mDNS, IPv6 (SLAAC, DHCPv6, static) on every interface. |
| 🔒 | **WireGuard VPN** | Built-in WireGuard client. |
| 🏠 | **MQTT and Home Assistant** | MQTT state and commands, Home Assistant discovery (incl. a firmware update entity) and HOMEd discovery. |
| 📶 | **Bluetooth** | Reads sensors, buttons, scales and beacons (BTHome, Xiaomi, ATC / pvvx ...) and sends them over MQTT to Home Assistant and HOMEd, or works as an ESPHome-compatible Bluetooth LE proxy. **Experimental**, off by default. |
| 📡 | **Infrared** | IR transmitter and receiver: learn and send codes, 152 protocols, remotes, air conditioners and fans over MQTT with Home Assistant and HOMEd discovery. |
| 🖥️ | **Web UI** | Dashboard and settings with live updates, light / dark theme, 14 languages, web login and IP access lists. |
| ♻️ | **Safe updates** | Update from GitHub or upload a file. A permanent **loader** installs updates and returns to the last good release when a new build keeps crashing. |
| 🧰 | **Maintenance** | Settings backup / restore, crash dumps, partition info, file manager, network logging (UDP, TCP, HTTP, MQTT, browser), 1-Wire DS18B20 temperature. |

Full list with screenshots: **[features page](https://xzg.xyzroe.cc/features/)**. Not every board has every feature (button, LEDs, Network/USB switch depend on the hardware).

<p align="center"><img src="docs/diagrams/architecture.svg" alt="XZG application and its ESP-IDF components" width="480"></p>

Drawing source: [docs/diagrams/architecture.py](docs/diagrams/architecture.py).

## 📸 Screenshots

The web interface (synthetic demo data, 14 real Zigbee device models): the status dashboard, the Zigbee devices tab and the migration bridge page:

<p align="center">
  <img src="docs/assets/screenshots/dashboard.png" width="32%" alt="Web interface: status dashboard">
  <img src="docs/assets/screenshots/zigbee-devices.png" width="32%" alt="Web interface: Zigbee devices">
  <img src="docs/bridge/page-en.png" width="32%" alt="Migration bridge page">
</p>

More screenshots of every page of the web interface are in the [wiki](https://xzg.xyzroe.cc/web-interface/).

## 🚀 Installation

1. **Web installer (recommended):** open **[xzg.xyzroe.cc/install](https://xzg.xyzroe.cc/install/)** in Chrome or Edge, connect the gateway by USB and pick your board.
2. **Manual:** download the files for your variant from the **[latest release](https://github.com/xyzroe/XZG/releases/latest)**:
   - `xzg-<variant>-<tag>-full.bin` at `0x0` for a clean install (**erases settings and Zigbee data**), or
   - the single files at the offsets listed in `flash.json` (keeps settings).
   - **Nightly** (last merge into `main`, not a stable release, never offered by the update check): the same files with `nightly` instead of the tag in the branch **[nightly](https://github.com/xyzroe/XZG/tree/nightly)**, permanent links `https://raw.githubusercontent.com/xyzroe/XZG/nightly/<file>`.
3. **Already on legacy XZG?** No USB needed, see [migration](#-migration-from-legacy-xzg).

After installation the gateway updates itself from GitHub releases (web UI, MQTT / Home Assistant update entity).

### Firmware variants

A variant is chip + flash size. Pick the one that matches your module.

| Variant | Hardware status |
| :-- | :-- |
| `esp32-4mb` | ✅ tested |
| `esp32-16mb` | ✅ tested |
| `esp32s3-8mb` | ✅ tested |
| `esp32-8mb` | ⚠️ untested with the current partition table |
| `esp32s3-4mb` | ⚠️ untested (loader tested) |
| `esp32s3-16mb` | ⚠️ untested (build and table checks only) |
| `esp32s3-8mb-octal`, `esp32s3-16mb-octal` | ⚠️ untested (only for quad flash + octal PSRAM modules) |
| `esp32-4mb-solo` | ✅ tested by a user on a UZG-01 ([#253](https://github.com/xyzroe/XZG/issues/253)) (only for ESP32-SOLO-1 / ESP32-S0WD, e.g. the first UZG-01 batch) |

Details: [docs/STORAGE_AND_UPDATES.md](docs/STORAGE_AND_UPDATES.md).

## 🎮 Supported devices

21 board profiles are built in ([`websrc/boards/boards.json`](websrc/boards/boards.json)); the board and radio are detected on first start, and pins / PHY can be edited for custom hardware.

| Vendor | Boards |
| :-- | :-- |
| Zig-Star | UZG-01, ZigStar LAN, LilyZig, Olizig |
| SMLIGHT | SLZB-06 |
| TubesZB | TubesZB-eth, TubesZB-eth_usb, TubesZB-poe, TubesZB-poe-2022, TubesZB-poe-2023 |
| cod.m | CZC-1.0 |
| HamGeek | HG POE Plus |
| SmartAll | SmartAll ZgwMix |
| Inswift | Inswift ETH-52P (also ETH-52P7: same pins), Inswift ETH-MG (MG21/MG24, also PoE: same pins) |
| LilyGO | T-ETH-Lite-ESP32 |
| Espressif | ESP-Thread-BR-S3 (ESP32-S3, W5500) |
| Other | SLS-classic, China-GW, WGNETZG, ZG-806Z, ZB-GW03-V1.2, Sonoff Dongle-M, Sonoff Dongle-MP10 (ESP32-S3; Ethernet CH390 not supported, Wi-Fi only) |

Per-board details (button, LEDs, Network/USB switch, Ethernet): [wiki](https://xzg.xyzroe.cc/features/#supported-devices).

LED note: up to three LEDs are supported (LED 1-3), as separate LEDs or as one RGB LED; what each LED shows for which event is set in a table on the General page ("Find device" blinks all of them for 10 s). The Inswift ETH-52P, ETH-MG and Sonoff Dongle-M presets have one RGB LED (green GPIO 14, blue GPIO 2, red GPIO 4); Sonoff Dongle-MP10 has one RGB LED on GPIO 11 (green), 12 (blue), 10 (red).

## 🔁 Migration from legacy XZG

A device with the old Arduino XZG cannot take the new firmware as a normal OTA (other app format and partition table). The **migration bridge** (ESP32) does it over the network: upload it through the update page of the old firmware, it moves the settings, installs the loader, and the loader installs the new firmware.

- **Single-core ESP32 (ESP32-SOLO-1)** needs a release with the `esp32-4mb-solo` variant. Without one the bridge refuses before it writes anything and starts the old firmware again. The migration on a real single-core board is not tested yet (the `solo` build itself is, installed over USB).
- Guide: [docs/MIGRATION_FROM_LEGACY_XZG.md](docs/MIGRATION_FROM_LEGACY_XZG.md)
- Wiki: [xzg.xyzroe.cc](https://xzg.xyzroe.cc)
- Old code: [`legacy` branch](https://github.com/xyzroe/XZG/tree/legacy)

**Why a rewrite?** The legacy firmware was built on Arduino with two OTA slots and no recovery path. The new one runs on plain ESP-IDF: one large app slot plus a permanent loader that installs updates and restores the last good release, a separate `persist` partition so Zigbee data survives updates, ESP32-S3 support and a local Zigbee coordinator.

## 📔 Documentation

| Topic | Document |
| :-- | :-- |
| User guide, features, hardware | [Wiki](https://xzg.xyzroe.cc) |
| Flash layout, boot and update flow, variants, device limits | [docs/STORAGE_AND_UPDATES.md](docs/STORAGE_AND_UPDATES.md) |
| Partition tables and loader handoff | [docs/PARTITIONS.md](docs/PARTITIONS.md) |
| Loader | [docs/LOADER.md](docs/LOADER.md) |
| Update from GitHub, release manifest | [docs/OTA_UPDATE.md](docs/OTA_UPDATE.md) |
| MQTT, Home Assistant, HOMEd | [docs/MQTT.md](docs/MQTT.md) |
| Radio firmware update (TI, Silicon Labs, ESP32-H2) | [docs/RADIO_FIRMWARE.md](docs/RADIO_FIRMWARE.md) |
| Bluetooth: sensors, proxy, MQTT | [docs/BLE.md](docs/BLE.md) |
| Infrared: wiring, presets, MQTT | [docs/IR.md](docs/IR.md) |
| Network: Wi-Fi TX power | [docs/NETWORK.md](docs/NETWORK.md) |
| IPv6: settings, status, services | [docs/IPV6.md](docs/IPV6.md) |
| Migration from legacy XZG | [docs/MIGRATION_FROM_LEGACY_XZG.md](docs/MIGRATION_FROM_LEGACY_XZG.md) |
| Releasing | [RELEASING.md](RELEASING.md) |

## 🛠️ Compiling from source

Requirements: [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/), Node.js (web files), Python 3.

```bash
git clone https://github.com/xyzroe/XZG.git
cd XZG
. $IDF_PATH/export.sh
tools/build_variant.sh esp32s3-8mb              # build into build-esp32s3-8mb/
tools/build_variant.sh esp32-4mb flash monitor  # any idf.py arguments
```

Variant names: `<esp32|esp32s3>-<4|8|16>mb[-octal]` (no 4 MB octal) and `esp32-4mb-solo`. Add `-minimal` to any variant (e.g. `esp32-4mb-minimal`) for a build without the local Zigbee coordinator: only the UART bridge and radio detection / flashing ([docs/RADIO_FIRMWARE.md](docs/RADIO_FIRMWARE.md)). A build changes no tracked file. Developer notes, layout and the web dev server (`node tools/web/devserver.mjs <device-ip> 3000`): [AGENTS.md](AGENTS.md).

### GitHub

Every pull request runs the `test_build` check. Releases are built by the `release` workflow, see [RELEASING.md](RELEASING.md).

## 🌍 Translations

The web UI speaks 14 languages: 🇬🇧 🇺🇦 🇨🇳 🇪🇸 🇵🇹 🇷🇺 🇫🇷 🇩🇪 🇯🇵 🇹🇷 🇮🇹 🇵🇱 🇨🇿 🇭🇺. Untranslated texts are shown in English. The gateway stores one language file: English comes with the firmware; when you choose another language in *Settings → General*, the gateway itself downloads it from GitHub (or the [GitHub mirror](docs/GITHUB_MIRROR.md)) and replaces the file, and after a web file system update it downloads it again. This needs internet access, also to switch back to English. Details: [docs/I18N.md](docs/I18N.md).

> 🤖 **Machine-translated, waiting for review by meatbags.** In December 2026 all missing strings in the 13 non-English languages were filled in with AI models:
> - **Qwen 3.8 27B** (run locally): the bulk of the translations;
> - **Claude Sonnet 5.6**: one label (device pictures) in every language.
>
> Expect mistakes. If you speak one of these languages, please check it on Weblate.

<a href="https://hosted.weblate.org/engage/xzg-fw/"><img src="https://hosted.weblate.org/widget/xzg-fw/multi-auto.svg" alt="Translation status per language"></a>

**Help translate XZG on [Weblate](https://hosted.weblate.org/projects/xzg-fw/)** - no coding needed. Translation files live in [`websrc/json/`](websrc/json/).

## 🖥️ Contribute

Contributions are welcome:

- Pull requests with fixes or features, see the [contribution guidelines](CONTRIBUTING.md) and the [code of conduct](CODE_OF_CONDUCT.md).
- Test new releases (especially the untested variants above) and [report issues](https://github.com/xyzroe/XZG/issues).
- Improve the [wiki](https://xzg.xyzroe.cc) and the translations.

## 🎉 Credits

Thanks to all developers and contributors who make this project possible, and special thanks to [@mercenaruss](https://github.com/mercenaruss/) for **Zig Star devices development**.

#### All contributors

<a href="https://github.com/xyzroe/XZG/graphs/contributors"><img src="https://contrib.rocks/image?repo=xyzroe/XZG" alt="Contributors"></a>

Built on:

- [espressif / esp-idf](https://github.com/espressif/esp-idf) and the Espressif components (MQTT, mDNS, Ethernet PHY drivers, W5500, 1-Wire, DS18B20, cJSON, zlib)
- [joltwallet / esp_littlefs](https://github.com/joltwallet/esp_littlefs)
- [fugo101 / wireguard_lwip](https://components.espressif.com/components/fugo101/wireguard_lwip)
- [xyzroe / xzg_zigbee_coordinator](https://github.com/xyzroe/xzg_zigbee_coordinator) (local Zigbee coordinator)
- [xyzroe / xzg_radio_component](https://github.com/xyzroe/xzg_radio_component) (radio chip detection and firmware flashing)
- [xyzroe / xzg_ble_component](https://github.com/xyzroe/xzg_ble_component) (Bluetooth sensors and proxy)
- [xyzroe / xzg_ir_component](https://github.com/xyzroe/xzg_ir_component) (infrared)

The legacy firmware and its libraries are credited in the [`legacy` branch](https://github.com/xyzroe/XZG/tree/legacy#-credits).

## 🤖 Built with AI

XZG is developed and maintained with the help of AI. The engineering work of the ESP-IDF rewrite (porting, builds and tests on real boards, CI, releases, documentation) was done by **The First**, an AI assistant running in [OpenClaw](https://github.com/openclaw/openclaw), under the owner's direction and review. Every decision and every merge stays with a human.

Models used:

- **Anthropic**
  - **Claude Opus 5.5** - architecture, code review, hard debugging, planning and reports. The one called in when a crash dump makes no sense yet.
  - **Claude Sonnet 5.5** - day-to-day coding, builds, tests and orchestration of the other agents. Did most of the typing and most of the waiting for compilers.
- **Z.ai**
  - **GLM 5.4** - documentation and wiki drafts. Wrote a lot of words so that humans had fewer to fix.

## 📄 License

XZG Firmware is released under the **GNU General Public License v3.0**, see [LICENSE](LICENSE).

Third-party components are under their own licenses.

---

<div align="center">Created with &#x2764;&#xFE0F; by <a href="https://xyzroe.cc/">xyzroe</a> © 2024-2027</div>
