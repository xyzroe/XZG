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
firmware releases need the **board variant** (chip + flash size — see [Builds & variants](builds.md)); the legacy Arduino releases have one
ESP32 image. Every stable release can be installed. The web installer does a **clean install**: it erases the whole flash
first, then writes bootloader, partition table, app, loader, web files and certificates (the same result as `-full.bin`), so
settings and Zigbee data are lost. To keep them, flash over USB with `flash.json` (see below) or update over the air.

## What a release contains

The release assets (`xzg-<variant>-<tag>.bin`, `-fs.bin`, `-boot.bin`, `-ptable.bin`, `-full.bin`, the loader, certificates, the migration bridge, `manifest.json`, `flash.json`) and the partition layout are described in [Builds & variants](builds.md).

!!! note "Not tested on hardware yet"
    `esp32-8mb`, `esp32s3-4mb`, `esp32s3-16mb` and both `-octal` variants are built and checked, but have not run on a real board with the current partition table; for `esp32-16mb` no hardware test is confirmed ([Builds & variants](builds.md#what-is-tested-on-hardware)).

## Flashing a device over USB

**Clean install** (blank or foreign device, or a full reset): write `xzg-<v>-<tag>-full.bin` at offset 0x0. This erases the settings (NVS) and the Zigbee data:

```
esptool --chip esp32 write-flash 0x0 xzg-esp32-4mb-<tag>-full.bin
```

Use `--chip esp32s3` for ESP32-S3 boards. Boards without USB auto-reset (for example ZigStar LAN): hold the boot button and run esptool with `--before no-reset`.

**Keep the settings and Zigbee data:** write each file listed for your variant in `flash.json` at its offset (bootloader, partition table, app, loader, web files, certs) and leave `nvs`, `otadata` and `persist` alone. This works only when the device already has the same partition table.

After the flash the bootloader starts the loader, which checks the app and the web files and starts the app. On the first start the board is detected again when the settings are empty.

## Already running XZG?

Use OTA instead: see [Update & recovery](update.md). Moving from the old Arduino-based XZG firmware works over the air with the migration bridge on supported devices (ESP32, see the table on the migration page) and imports the settings; a USB flash is only the fallback for unsupported layouts or recovery. See [Migration](migration.md).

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
modules (N16R8, N8R8). If unsure, the device web UI (Hardware page) or esptool `flash-id` shows the flash size. Details: [Builds & variants](builds.md).

<br>Powered by <a href="https://esphome.github.io/esp-web-tools/" target="_blank">ESP Web Tools</a><br>
