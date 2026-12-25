---
title: XZG - Web Flasher
description: Web Installer for XZG Firmware
---

<style>
  .md-content__button { display: none; }
</style>

# XZG - Web Flasher

The [web installer](#web-installer) below writes a release straight from the browser (Chrome or Edge on a desktop, Web Serial). New
firmware releases need the **board variant** (chip + flash size — see [Builds & variants](builds.md)); the legacy Arduino releases have one
ESP32 image. Every stable release can be installed. By default the web installer does a **clean install**: it erases the whole flash first, then writes bootloader, partition table, app, loader, web files and certificates (the same result as `-full.bin`), so settings and Zigbee data are lost. When the board already has the same partition layout, it can keep them instead (checkbox in step 3); otherwise update over the air.

## Web installer

<div id="xzgInstaller" class="xi" markdown="0" data-first-boot="../quick-start/#2-first-boot">
<div id="noSerial" class="xi-msg xi-warn xi-nos" hidden><b>This browser has no Web Serial.</b> Use Chrome or Edge on a desktop
  computer, or flash with esptool from the command line: see <a href="#flashing-a-device-over-usb">Flashing a device over USB</a>.</div>
<ol class="xi-steps">
  <li class="xi-step is-active" data-step="connect">
    <div class="xi-head"><span class="xi-num" aria-hidden="true"></span><div><h3>Connect</h3>
      <p>Plug the gateway in over USB and choose its serial port. The board is only read, nothing is written yet.</p></div></div>
    <div class="xi-body">
      <div class="xi-row">
        <button id="btnConnect" class="md-button md-button--primary" type="button">Connect board</button>
        <button id="btnOtherPort" class="md-button" type="button" style="visibility:hidden">Use another port</button>
        <a id="serialHelpLink" class="xi-link" href="#">Port not listed?</a>
      </div>
      <div id="serialHelp" class="xi-help" hidden>Install the USB driver of the board (for example
        <a href="https://www.wch-ic.com/downloads/CH341SER_ZIP.html" target="_blank" rel="noopener">CH340/CH341</a> or
        <a href="https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers" target="_blank" rel="noopener">CP210x</a>),
        use a USB cable that carries data, and close other programs that hold the port. Boards without auto-reset: hold BOOT
        while plugging in.</div>
      <div id="connectMsg" class="xi-msg" role="status" aria-live="polite"></div>
    </div>
  </li>
  <li class="xi-step is-off" data-step="board">
    <div class="xi-head"><span class="xi-num" aria-hidden="true"></span><div><h3>Board</h3>
      <p>What the chip reports about itself.</p></div></div>
    <div class="xi-body">
      <dl id="boardCard" class="xi-card is-empty">
        <div class="xi-wide"><dt>Chip</dt><dd id="bChip">—</dd></div>
        <div><dt>Flash</dt><dd id="bFlash">—</dd></div>
        <div><dt>PSRAM</dt><dd id="bPsram">—</dd></div>
        <div><dt>Installed layout</dt><dd id="bTable">—</dd></div>
        <div class="xi-wide"><dt>Device</dt><dd id="bId">—</dd></div>
      </dl>
    </div>
  </li>
  <li class="xi-step is-off" data-step="firmware">
    <div class="xi-head"><span class="xi-num" aria-hidden="true"></span><div><h3>Firmware</h3>
      <p>The variant must match the chip, flash size and PSRAM: <a href="../builds/">Builds &amp; variants</a>.</p></div></div>
    <div class="xi-body">
      <div class="xi-fields">
        <label class="xi-field"><span>Version</span><select id="firmwareVersion"><option>loading…</option></select></label>
        <label class="xi-field"><span>Variant</span><select id="firmwareVariant"></select></label>
      </div>
      <div id="variantMsg" class="xi-msg" role="status" aria-live="polite"></div>
      <label id="keepLabel" class="xi-check is-disabled"><input id="keepSettings" type="checkbox" disabled>
        <span>Keep settings and Zigbee data <small>(only when the board already has the same partition layout; otherwise the
        whole flash is erased)</small></span></label>
    </div>
  </li>
  <li class="xi-step is-off" data-step="install">
    <div class="xi-head"><span class="xi-num" aria-hidden="true"></span><div><h3>Install</h3>
      <p>Writes bootloader, partition table, app, loader, web files and certificates over the same port.</p></div></div>
    <div class="xi-body">
      <div class="xi-row"><button id="btnInstall" class="md-button md-button--primary" type="button" disabled>Install</button></div>
      <div id="prog" class="xi-prog" role="progressbar" aria-valuemin="0" aria-valuemax="100" aria-valuenow="0">
        <div class="xi-track"><div id="progBar" class="xi-bar"></div></div>
        <div class="xi-proglabel"><span id="progText">Waiting</span><span id="progPct">0 %</span></div>
      </div>
      <div id="installMsg" class="xi-msg" role="status" aria-live="polite"></div>
    </div>
  </li>
  <li class="xi-step is-off" data-step="device">
    <div class="xi-head"><span class="xi-num" aria-hidden="true"></span><div><h3>Open the gateway</h3>
      <p>After the install the board restarts; its address is read from the boot log (in your browser only).</p></div></div>
    <div class="xi-body">
      <div id="deviceMsg" class="xi-msg" role="status" aria-live="polite"></div>
      <div id="deviceLinks" class="xi-row xi-links"></div>
      <div class="xi-row"><button id="btnFind" class="md-button" type="button" disabled>Find device again</button>
        <small class="xi-hint">Without USB: open <code>http://XZG-XXXX.local/</code> (last 4 hex digits of the Ethernet MAC) or look
        the IP up in your router.</small></div>
    </div>
  </li>
</ol>
</div>

**Which variant?** ESP32 boards with 4 MB flash (most LAN gateways) use `esp32-4mb`; ESP32
boards with 8 or 16 MB use `esp32-8mb` / `esp32-16mb`; ESP32-S3 boards use `esp32s3-<flash>mb`, with `-octal` for octal PSRAM
modules (N16R8, N8R8). ESP32 modules with one CPU core (ESP32-SOLO-1) need `esp32-4mb-solo`. If unsure, the device web UI (Hardware page) or esptool `flash-id` shows the flash size. Details: [Builds & variants](builds.md).

Flashing runs in the browser with <a href="https://github.com/espressif/esptool-js" target="_blank" rel="noopener">esptool-js</a> (Web Serial); nothing is uploaded anywhere.

## What a release contains

The release assets (`xzg-<variant>-<tag>.bin`, `-fs.bin`, `-boot.bin`, `-ptable.bin`, `-full.bin`, the loader, certificates, the migration bridge, `manifest.json`, `flash.json`) and the partition layout are described in [Builds & variants](builds.md).

!!! note "Not tested on hardware yet"
    `esp32-8mb`, `esp32s3-4mb`, `esp32s3-16mb`, `esp32-4mb-solo` and both `-octal` variants are built and checked, but have not run on a real board with the current partition table ([Builds & variants](builds.md#what-is-tested-on-hardware)).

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
