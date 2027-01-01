# Builds & variants

Each release has nine **variants** (chip + flash size).

## Variants

| Variant | Chip | Flash | Hardware-tested |
|---|---|---|---|
| `esp32-4mb` | ESP32 | 4 MB | :material-check: yes — most classic LAN gateways |
| `esp32-8mb` | ESP32 | 8 MB | :material-close: built, not tested |
| `esp32-16mb` | ESP32 | 16 MB | :material-check: yes — SONOFF Dongle Max (clean install) |
| `esp32s3-4mb` | ESP32-S3 | 4 MB | :material-close: built, not tested |
| `esp32s3-8mb` | ESP32-S3 | 8 MB | :material-check: yes |
| `esp32s3-16mb` | ESP32-S3 | 16 MB | :material-close: built, not tested |
| `esp32s3-8mb-octal` | ESP32-S3, octal PSRAM | 8 MB | :material-close: built, not tested |
| `esp32s3-16mb-octal` | ESP32-S3, octal PSRAM | 16 MB | :material-close: built, not tested |
| `esp32-4mb-solo` | ESP32 with **one CPU core** (ESP32-SOLO-1, ESP32-S0WD) | 4 MB | :material-check: user report: UZG-01 (ESP32-S0WD); releases after 20261225 |

!!! note "The variant follows the partition table, not the chip"
    A 16 MB chip flashed with the 8 MB table is `*-8mb`. The flash size is shown on the device's Hardware page or by `esptool flash-id`.

**Which variant?** ESP32 with 4 MB flash (most LAN gateways): `esp32-4mb`; ESP32 with 8 / 16 MB: `esp32-8mb` / `esp32-16mb`; ESP32-S3: `esp32s3-<flash>mb`, with `-octal` for modules with octal PSRAM (N16R8, N8R8).

**One CPU core?** Some gateways (part of the first UZG-01 batch) have an ESP32-SOLO-1 and need `esp32-4mb-solo`; other ESP32 builds do not start on them. The web installer, built-in update and migration bridge choose it automatically. In the old firmware check the **number of cores** on the start page, not the chip name.

### Differences between the variants

- Every variant includes the Zigbee coordinator. (From source, `tools/build_variant.sh <variant>-minimal` builds without it.)
- Bluetooth works on ESP32 and ESP32-S3; with PSRAM on ESP32-S3 it leaves much more internal heap ([Bluetooth](bluetooth-proxy.md)).
- ESP32-S3 has no internal Ethernet MAC; it uses a W5500 over SPI (see [Supported hardware](hardware.md)).

## Release channels

| Channel | What it is | Where it appears |
|---|---|---|
| **Stable** | tagged releases (`YYYYMMDD[.n]`), published as *Latest* | GitHub releases, the [web installer](install.md), the built-in updater |
| **Nightly** | last merge into `main`, branch [`nightly`](https://github.com/xyzroe/XZG/tree/nightly) | manual download only; never offered by the update check |

The version string is build date plus commit, e.g. `20261224 (abc1234)`. A release is *newer* only if its build timestamp is later; the same tag shows *Up to date*.

## Nightly builds

A device on a nightly shows *Up to date* until a stable release from a newer commit exists.

- Files: same names as a release with `nightly` instead of the tag (no `XZG_*.ota.bin`). Links: `https://raw.githubusercontent.com/xyzroe/XZG/nightly/<file>`; list: <https://github.com/xyzroe/XZG/tree/nightly>.
- Loader and certificates are not refreshed from a nightly. When you install the app image, also upload `xzg-<variant>-nightly-fs.bin` (or flash with `flash.json`); otherwise outdated web files fail with `FS: HTTP 404`.

## How many devices fit?

!!! note "Measured"
    Measured on real boards in January 2027 ([#371](https://github.com/xyzroe/XZG/issues/371)). Zigbee counts use synthetic device records; runs were short and not repeated. Full table: [capacity](https://github.com/xyzroe/XZG/blob/main/docs/capacity/README.md).

| Board | Zigbee (built-in coordinator) | Bluetooth sensors | IR presets |
|---|---|---|---|
| ESP32 without PSRAM | 24 (without Bluetooth) | 8 with the serial bridge + MQTT; 12 alone | 24 |
| ESP32 with PSRAM | 64, with 32 Bluetooth + 16 rules + IR | 32 | 128 |
| ESP32-S3 with PSRAM | 128, with 32 Bluetooth + 16 rules + IR | 32 | 128 |
| ESP32 with one core (`solo`), S3 without PSRAM | not measured | not measured | 24 |

### Supported combinations

- **ESP32 without PSRAM**
    - Built-in Zigbee coordinator (24 devices) + MQTT + 16 rules + IR: supported.
    - Serial bridge of the radio (Zigbee2MQTT, ZHA) + MQTT + Bluetooth (proxy with one Home Assistant client, **or** reading up to 8 sensors): supported. In normal use at least 19 KB of memory stays free.
    - Built-in Zigbee coordinator + Bluetooth: best effort. Nothing is blocked, the web interface shows a warning, and Bluetooth switches itself off when memory stays low.
- **ESP32 with PSRAM**: Zigbee 64 + 16 rules + Bluetooth 32 + IR, all at once.
- **ESP32-S3 with PSRAM**: everything at once, Zigbee 128.

- At most **32 Bluetooth** devices can be added on any board.
- Extra services (Wi-Fi with Ethernet, WireGuard, many browser tabs re-loading pages at once) reduce this.
- No Zigbee limit applies when the radio is only used through the serial bridge (Zigbee2MQTT, ZHA).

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
| `manifest.json` | Release information for the built-in update |
| `flash.json` | Offset of every file, for a USB flash that keeps the settings |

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

- **Tested on hardware:** `esp32-4mb` and `esp32s3-8mb`, and a clean install of `esp32-16mb` (SONOFF Dongle Max); `esp32-4mb-solo` on a UZG-01 with ESP32-S0WD ([user report](https://github.com/xyzroe/XZG/issues/253): web installer over USB, ZHA over the serial bridge, update to 20261230; MQTT, the local coordinator and the migration bridge were not tested on a single-core chip); the update flow and the loader were tested too, the migration bridge (ESP32 only) as described in [Migration](migration.md).
- **Built, not tested on hardware:** `esp32-8mb`, `esp32s3-4mb`, `esp32s3-16mb`, both `-octal`.

Running an untested variant? Please report results ([About](about.md#report)).
