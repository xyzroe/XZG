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

!!! warning "Pending the first release"
    The web installer below needs **one full flash image** (bootloader, partition table and app merged, written at offset 0x0). The current release assets do not contain such an image, and no web-installer manifest is published yet. Until that changes, the **INSTALL** button cannot flash this firmware. Use the manual methods further down.

## What a release contains

A GitHub release of this firmware has only these assets:

| Asset | Use |
|---|---|
| `XZG_esp-idf.bin` | Application image (OTA update) |
| `littlefs.bin` | Web UI image (OTA update) |
| `manifest.json` | Release information for the built-in update check |

There is **no** bootloader, partition table or merged `full.bin` in a release. Those are needed to flash a blank or foreign ESP32 over USB.

## Flashing a blank device over USB

Full flash offsets (4 MB flash, `dio`, 40 MHz):

| Offset | File |
|---|---|
| 0x1000 | `bootloader.bin` |
| 0x8000 | `partition-table.bin` |
| 0xE000 | `ota_data_initial.bin` |
| 0x10000 | `XZG_esp-idf.bin` |
| 0x330000 | `littlefs.bin` |

The first three files come from a build of the firmware (`idf.py build`; flash with `idf.py flash` or esptool `write-flash`). Boards without USB auto-reset (for example ZigStar LAN): hold the boot button and run esptool with `--before no-reset`.

To start clean (the board is detected again), erase the flash first. With non-empty settings the saved board is reused.

## Already running XZG?

Use OTA instead: see [Update](./quick-start.md#update). Moving from the old Arduino-based XZG firmware works over the air with the migration bridge on supported devices (ESP32, 4 MB flash, old partition layout) and imports the settings; a USB flash is only the fallback for unsupported layouts or recovery. See [Migration](./migration.md).

## Web installer (ESP Web Tools)

<ol>
  <li>Plug in your gateway to a USB port.</li>
  <li id="coms">Hit "Install" and select the correct COM port. <a onclick="showSerialHelp()">No device found?</a></li>
  <li>Use Chrome or Edge on a desktop (Web Serial).</li>
</ol>

<div class="web-install">
<div class="pick-variant">
  <select id="firmwareVersion" onchange="updateManifestUrl()">
    
  </select>
</div>

<script type="module" src="https://unpkg.com/esp-web-tools@9/dist/web/install-button.js?module"></script>


<esp-web-install-button manifest="" class="button-connect">
  <button slot="activate" class="md-button md-button--primary">INSTALL</button>
  <span slot="unsupported">Use Chrome Desktop</span>
  <span slot="not-allowed">Not allowed to use this on HTTP!</span>
</esp-web-install-button>
<br>
<div>
<a href="http://XZG-XXXX.local/" target="_blank"><button class="md-button">Open the device web UI (replace XXXX with your device ID)</button></a>
</div>
</div>

<br>Powered by <a href="https://esphome.github.io/esp-web-tools/" target="_blank">ESP Web Tools</a><br>

<script>
function loadFirmwareVersions() {
    fetch('https://api.github.com/repos/xyzroe/XZG/releases')
        .then(response => response.json())
        .then(data => {
            const select = document.getElementById('firmwareVersion');
            select.innerHTML = '';
            data.forEach(release => {
                const option = document.createElement('option');
                option.value = `https://raw.githubusercontent.com/xyzroe/XZG/releases/${release.tag_name}/manifest.json`;
                option.textContent = release.tag_name;
                select.appendChild(option);
            });
            updateManifestUrl();
        })
        .catch(error => console.error('Error fetching releases:', error));
}

function updateManifestUrl() {
    var selectedManifest = document.getElementById('firmwareVersion').value;
    var installButton = document.querySelector('esp-web-install-button');
    installButton.setAttribute('manifest', selectedManifest);
}

function showSerialHelp() {
    document.getElementById('coms').innerHTML = `Hit "Install" and select the correct COM port.<br><br>
    You might be missing the drivers for your board.<br>
    Here are drivers for one of the most popular chip:
    <a href="https://sparks.gogo.co.nz/ch340.html" target="_blank">CH340C</a><br><br>
    Make sure your USB cable supports data transfer.<br><br>
    `;
}
loadFirmwareVersions();
</script>