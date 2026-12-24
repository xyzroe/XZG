---
title: XZG - Web Flasher
description: Web Installer for XZG Firmware
---

<style>
  .md-content__button {
    display: none;
  }
  .md-sidebar--primary {
      display: none;
  }
  .md-content {
      margin-left: 0 !important; 
  }
</style>

# XZG - Web Flasher

The **INSTALL** button below writes a release straight from the browser (Chrome or Edge on a desktop, Web Serial). New
firmware releases need the **board variant** (chip + flash size, see the table below); the legacy Arduino releases have one
ESP32 image. Every stable release can be installed. The web installer does a **clean install**: it erases the whole flash
first, then writes bootloader, partition table, app, loader, web files and certificates (the same result as `-full.bin`), so
settings and Zigbee data are lost. To keep them, flash over USB with `flash.json` (see below) or update over the air.

## What a release contains

Firmware files are built per **variant** = chip + flash size: `esp32-4mb`, `esp32-8mb`, `esp32-16mb`, `esp32s3-4mb`, `esp32s3-8mb`, `esp32s3-16mb`, and `esp32s3-8mb-octal`, `esp32s3-16mb-octal` for modules with octal PSRAM. For a variant `<v>` and a release tag `<tag>`:

| Asset | Use |
|---|---|
| `xzg-<v>-<tag>.bin` | Application (goes to `app0`) |
| `xzg-<v>-<tag>-fs.bin` | Web interface files (LittleFS, goes to `littlefs`) |
| `xzg-<v>-<tag>-boot.bin` | Bootloader |
| `xzg-<v>-<tag>-ptable.bin` | Partition table |
| `xzg-<v>-<tag>-full.bin` | Everything merged, written at 0x0: **clean install**, erases settings and Zigbee data |
| `xzg-loader-<chip>-<tag>.bin` | The [loader](tools.md#loader-and-recovery) (one per chip, for every flash size) |
| `xzg-certs-<tag>.bin` | TLS root certificates used for downloads |
| `xzg-bridge-esp32-<tag>.bin` | [Migration bridge](migration.md) for the old firmware |
| `manifest.json` | Release information for the built-in update (schema 2) |
| `flash.json` | Offset of every file, for a USB flash that keeps the settings |

!!! note "Not tested on hardware yet"
    `esp32-8mb`, `esp32s3-4mb` (app image), `esp32s3-16mb` and both `-octal` variants are built and checked, but have not run on a real board with the current partition table.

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

The variant name follows the **installed** table, not the chip: a 16 MB chip with the 8 MB table is `*-8mb`.

## Flashing a device over USB

**Clean install** (blank or foreign device, or a full reset): write `xzg-<v>-<tag>-full.bin` at offset 0x0. This erases the settings (NVS) and the Zigbee data:

```
esptool --chip esp32 write-flash 0x0 xzg-esp32-4mb-<tag>-full.bin
```

Use `--chip esp32s3` for ESP32-S3 boards. Boards without USB auto-reset (for example ZigStar LAN): hold the boot button and run esptool with `--before no-reset`.

**Keep the settings and Zigbee data:** write each file listed for your variant in `flash.json` at its offset (bootloader, partition table, app, loader, web files, certs) and leave `nvs`, `otadata` and `persist` alone. This works only when the device already has the same partition table.

After the flash the bootloader starts the loader, which checks the app and the web files and starts the app. On the first start the board is detected again when the settings are empty.

## Already running XZG?

Use OTA instead: see [Update](./quick-start.md#6-update). Moving from the old Arduino-based XZG firmware works over the air with the migration bridge on supported devices (ESP32, see the table on the migration page) and imports the settings; a USB flash is only the fallback for unsupported layouts or recovery. See [Migration](./migration.md).

## Web installer (ESP Web Tools)

<div id="xzgInstaller" class="web-install" markdown="0">
<ol>
  <li>Plug in your gateway to a USB port.</li>
  <li>Pick the version and, for the new firmware, the variant of your board.</li>
  <li>Hit "Install" and select the correct COM port. <a id="serialHelpLink" href="javascript:void(0)">No device found?</a></li>
</ol>
<div id="serialHelp" style="display:none">You might be missing the drivers for your board, for example
  <a href="https://sparks.gogo.co.nz/ch340.html" target="_blank">CH340C</a>. Make sure your USB cable supports data transfer.</div>
<p id="installNotice" style="display:none"><b>Only legacy releases are listed:</b> the release index could not be loaded.</p>
<div class="pick-variant">
  <label>Version <select id="firmwareVersion"><option>loading…</option></select></label>
  <span id="variantWrap"><label>Variant <select id="firmwareVariant"></select></label></span>
</div>
<p id="installInfo"></p>
<esp-web-install-button manifest="" class="button-connect">
  <button slot="activate" class="md-button md-button--primary">INSTALL</button>
  <span slot="unsupported">Use Chrome or Edge on a desktop</span>
  <span slot="not-allowed">Not allowed to use this on HTTP!</span>
</esp-web-install-button>
<br>
<div>
<a href="http://XZG-XXXX.local/" target="_blank"><button class="md-button">Open the device web UI (replace XXXX with your device ID)</button></a>
</div>
</div>

**Which variant?** ESP32 boards with 4 MB flash (most LAN gateways) use `esp32-4mb`; ESP32
boards with 8 or 16 MB use `esp32-8mb` / `esp32-16mb`; ESP32-S3 boards use `esp32s3-<flash>mb`, with `-octal` for octal PSRAM
modules (N16R8, N8R8). If unsure, the device web UI (Hardware page) or esptool `flash-id` shows the flash size.

<br>Powered by <a href="https://esphome.github.io/esp-web-tools/" target="_blank">ESP Web Tools</a><br>
