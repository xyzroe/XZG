# Builds & variants

The XZG firmware is released in nine **variants** — combinations of chip and flash size — so every board gets a build that fits. This page explains which variant to install, what a release contains, how the flash is laid out, and what is tested on hardware.

## Variants

| Variant | Chip | Flash | Hardware-tested |
|---|---|---|---|
| `esp32-4mb` | ESP32 | 4 MB | :material-check: yes — most classic LAN gateways |
| `esp32-8mb` | ESP32 | 8 MB | :material-close: built, not tested |
| `esp32-16mb` | ESP32 | 16 MB | :material-check: yes — SONOFF Dongle Max (clean install of 20261224, Ethernet up) |
| `esp32s3-4mb` | ESP32-S3 | 4 MB | :material-close: built, not tested |
| `esp32s3-8mb` | ESP32-S3 | 8 MB | :material-check: yes |
| `esp32s3-16mb` | ESP32-S3 | 16 MB | :material-close: built, not tested |
| `esp32s3-8mb-octal` | ESP32-S3, octal PSRAM | 8 MB | :material-close: built, not tested |
| `esp32s3-16mb-octal` | ESP32-S3, octal PSRAM | 16 MB | :material-close: built, not tested |
| `esp32-4mb-solo` | ESP32 with **one CPU core** (ESP32-SOLO-1, ESP32-S0WD) | 4 MB | :material-close: not tested on a single-core chip; releases after 20261225 |

!!! note "The variant follows the partition table, not the chip"
    The name is built from the chip and the **installed partition table**: a 16 MB chip flashed with the 8 MB table is `*-8mb`. If unsure, the device web UI (Hardware page) or `esptool flash-id` shows the flash size.

**Which variant?** ESP32 boards with 4 MB flash (most LAN gateways) use `esp32-4mb`; ESP32 boards with 8 or 16 MB use `esp32-8mb` / `esp32-16mb`; ESP32-S3 boards use `esp32s3-<flash>mb`, with `-octal` for modules with octal PSRAM (N16R8, N8R8).

**One CPU core?** A few gateways (known: part of the first UZG-01 batch) have an ESP32-SOLO-1. They need `esp32-4mb-solo`; every other ESP32 build stops at the start on them. The web installer reads the number of cores from the chip, and the built-in update and the migration bridge choose by it as well. In the old firmware look at the **number of cores** on the start page, not at the chip name.

### Differences between the variants

- The Zigbee coordinator is part of **every** released variant. When building from source, `tools/build_variant.sh <variant>-minimal` makes a build without it (UART bridge and radio flashing only).
- Bluetooth (proxy and sensor reading) works on ESP32 and ESP32-S3; on ESP32-S3 boards with PSRAM the BLE host memory is taken from PSRAM, which leaves much more internal heap ([Bluetooth](bluetooth-proxy.md)).
- ESP32-S3 boards have no internal Ethernet MAC: they use a W5500 PHY over SPI instead (see [Supported hardware](hardware.md)).

## Release channels

| Channel | What it is | Where it appears |
|---|---|---|
| **Stable** | tagged releases (`YYYYMMDD[.n]`), published as *Latest* | GitHub releases, the [web installer](install.md), the built-in updater |
| **Nightly** | build of the last merge into `main`, in the branch [`nightly`](https://github.com/xyzroe/XZG/tree/nightly) — not a GitHub release, no tag | manual download only; never offered by the update check |

Both channels contain the same set of assets. The version string is the build date plus the git commit (for example `20261224 (abc1234)`). A release counts as *newer* only when its build timestamp is later than that of the running firmware — the same tag shows *Up to date*.

## Nightly builds

Every merge into `main` (docs-only changes are skipped) rebuilds the orphan branch `nightly`: one commit with the release files of tag `nightly` and a README. There is no GitHub release and no tag for it, and the built-in update check never offers it. A device running a nightly reports *Up to date* until a stable release from a newer commit exists, then offers it.

The files are the same as a release with `nightly` in place of the date: `xzg-<variant>-nightly.bin`, `-fs.bin`, `-full.bin`, `-boot.bin`, `-ptable.bin` (nine variants), `xzg-loader-<chip>-nightly.bin`, `xzg-certs-nightly.bin`, `xzg-bridge-esp32-nightly.bin`, plus `manifest.json` and `flash.json`. There is no `XZG_*.ota.bin` for nightly (the legacy version comparison cannot order "nightly").

- Permanent links, no login: `https://raw.githubusercontent.com/xyzroe/XZG/nightly/<file>`; file list: <https://github.com/xyzroe/XZG/tree/nightly>.
- A nightly has no release of its own, so the loader/certs refresh is skipped silently: if you install the app image, upload `xzg-<variant>-nightly-fs.bin` as well (or flash with `flash.json`), or a stale web interface cannot be fetched (error `FS: HTTP 404`).

## How many devices fit?

!!! note "Rough estimates"
    These numbers are **calculated** from memory measurements, not tested with real devices. Treat them as a guide.

Every Zigbee or Bluetooth device the gateway handles itself takes memory. The table counts both together, for a mostly-Zigbee setup (about 4 of 5 devices Zigbee).

| Board | Devices | With infrared in use |
|---|---|---|
| ESP32 without PSRAM | about 15 | about 11 |
| ESP32 with one core (`solo`) | about 20 | about 15 |
| ESP32-S3 without PSRAM | about 25–30 (not measured) | about 25–30 |
| 4 MB flash with PSRAM | about 50 | about 40 |
| 8 or 16 MB flash with PSRAM | about 160 | about 160 |

- At most **32 Bluetooth** devices can be added on any board.
- Each extra service (Wi-Fi together with Ethernet, WireGuard, many MQTT clients) leaves less memory, so fewer devices fit.
- The Zigbee device limit itself is set on the Zigbee page, see [Zigbee coordinator](zigbee.md).
- These limits do not apply when the radio is used only through the serial bridge (Zigbee2MQTT, ZHA): then the devices live in your Zigbee software, not on the gateway.

## What a release contains

For a variant `<v>` and a release tag `<tag>`:

| Asset | Use |
|---|---|
| `xzg-<v>-<tag>.bin` | Application image (goes to `app0`) |
| `xzg-<v>-<tag>-fs.bin` | Web interface files (LittleFS image, goes to `littlefs`) |
| `xzg-<v>-<tag>-boot.bin` | Bootloader |
| `xzg-<v>-<tag>-ptable.bin` | Partition table |
| `xzg-<v>-<tag>-full.bin` | Everything merged, written at offset 0x0 — **clean install**, erases settings and Zigbee data |
| `xzg-loader-<chip>-<tag>.bin` | The [loader](update.md#loader-and-recovery) (one per chip, for every flash size) |
| `xzg-certs-<tag>.bin` | TLS root certificates used for downloads |
| `xzg-bridge-esp32-<tag>.bin` | [Migration bridge](migration.md) for the old firmware |
| `manifest.json` | Release information for the built-in update (schema 2) |
| `flash.json` | Offset of every file, for a USB flash that keeps the settings |

Which of these you actually need is described in [Install](install.md) (web installer, USB flash) and [Update & recovery](update.md) (over-the-air update).

## Partition layout

The same three tables are used on ESP32 and ESP32-S3, one per flash size. The partition table is at 0x8000, the bootloader at 0x1000 (ESP32) or 0x0 (ESP32-S3).

| Partition | Purpose | 4 MB | 8 MB | 16 MB |
|---|---|---|---|---|
| `nvs` | Settings, Zigbee network parameters, update state | 0x9000, 20 KB | same | same |
| `otadata` | Which app starts | 0xE000, 8 KB | same | same |
| `app0` | The only app slot | 0x10000, 2176 KB | 0x10000, 4224 KB | 0x10000, 9856 KB |
| `loader` | Permanent small firmware that installs updates | 0x230000, 768 KB | 0x430000 | 0x9B0000 |
| `persist` | Zigbee data (devices, groups) and OTA files for Zigbee devices; never touched by an update | 0x2F0000, 256 KB | 0x4F0000, 2 MB | 0xA70000, 4 MB |
| `littlefs` | Web interface files only | 0x330000, 704 KB | 0x6F0000, 960 KB | 0xE70000, 1472 KB |
| `coredump` | Crash dumps | 0x3E0000 | 0x7E0000 | 0xFE0000 |
| `certs` | TLS root certificates | 0x3FC000, 16 KB | 0x7FC000 | 0xFFC000 |

The device shows its installed table on **Tools -> Debug -> Partitions** ([Tools](tools.md#debug-tab)).

![Debug page, Partitions card](assets/images/wiki/debug-partitions.png)

## What is tested on hardware

- **Tested on hardware:** `esp32-4mb` and `esp32s3-8mb`, and a clean install of `esp32-16mb` (SONOFF Dongle Max, ESP32-D0WDR2-V3), including the update flow, the loader and the migration bridge (see [Update & recovery](update.md) and [Migration](migration.md)).
- **Built and checked, but not tested on hardware:** `esp32-8mb`, `esp32s3-4mb`, `esp32s3-16mb` and both `-octal` variants. `esp32-4mb-solo` ran on a dual-core ESP32 only, not on a real ESP32-SOLO-1.

!!! tip
    Running an untested variant? Your reports help close the gaps — see [About](about.md) for where to report.
