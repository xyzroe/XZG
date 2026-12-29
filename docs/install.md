---
title: XZG - Web Flasher
description: Web Installer for XZG Firmware
---

<style>
  .md-content__button { display: none; }
</style>

# XZG - Web Flasher

Flash any stable release from the browser (Chrome or Edge on a desktop, Web Serial, via <a href="https://github.com/espressif/esptool-js" target="_blank" rel="noopener">esptool-js</a>; nothing is uploaded). Pick the **board variant** of your board ([Builds & variants](builds.md)); legacy Arduino releases have one ESP32 image.

!!! warning "Clean install by default"
    The installer erases the whole flash (same as `-full.bin`): **settings and Zigbee data are lost**. To keep them, tick the checkbox in step 3 — possible only when the board already has the same partition layout. A device already running XZG is better updated over the air ([Update & recovery](update.md)).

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

**Which variant?** See [Builds & variants](builds.md#variants) — for example `esp32-4mb` for most ESP32 LAN gateways, `esp32-4mb-solo` for single-core ESP32-SOLO-1. Only some variants are [tested on hardware](builds.md#what-is-tested-on-hardware).

## Flashing a device over USB

**Clean install** (blank or foreign device, full reset): write `xzg-<v>-<tag>-full.bin` at 0x0. Erases settings (NVS) and Zigbee data:

```
esptool --chip esp32 write-flash 0x0 xzg-esp32-4mb-<tag>-full.bin
```

Use `--chip esp32s3` for ESP32-S3 boards. Boards without USB auto-reset (for example ZigStar LAN): hold the boot button and run esptool with `--before no-reset`.

**Keep settings and Zigbee data** (only with the same partition table already on the device): write each file of your variant from `flash.json` at its offset; leave `nvs`, `otadata` and `persist` alone.

With empty settings the board is auto-detected again on first start.

## Already running XZG?

- Current firmware: update over the air, see [Update & recovery](update.md).
- Old Arduino-based XZG: the [migration bridge](migration.md) moves supported ESP32 devices over the air and imports the settings; USB is the fallback.
