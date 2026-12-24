# Update & recovery

How the XZG firmware updates itself over the network, and how to get a device back when an update or a flash goes wrong. No USB cable and no server needed: updates come straight from GitHub releases of `xyzroe/XZG`.

- **ESP32 firmware** — updated over the air from the web UI, MQTT or the API; a local file goes through the loader.
- **Zigbee radio firmware** — not updated by the gateway itself; flash it from the browser with XZG-MT ([Flash mode](serial-zigbee.md#flash-mode)).
- **Old (Arduino-based) XZG firmware** — cannot be updated directly; use the [migration bridge](migration.md).

## Update from GitHub

The **Firmware update** card on the **Tools** page (System tab) checks the official releases of `xyzroe/XZG` — the repository is fixed and not configurable. A badge appears on the Tools menu entry when an update is available.

![Tools page, Firmware update card](assets/images/wiki/tools-firmware-update-card.png)

| Row / button | Description |
|---|---|
| Installed version | Version currently running |
| Latest version | Newest release found |
| Board variant | Chip + flash size of the installed partition table, for example `esp32-4mb` or `esp32s3-8mb`. The device takes only the files of this variant |
| Last check | Time of last check, or "never" |
| **Check** | Look for a newer release |
| **Install** | Enabled only when an update is available. Asks "Install version {{v}}? The device restarts into the loader, which downloads and starts it." |
| **Releases and versions…** | List of releases (pre-releases are tagged; a release without files for this board shows "no firmware for this device"); lets you pick another or older version |
| Release notes | Link to the notes |

### How an update works

1. The device downloads the release `manifest.json` (schema 2) and takes the entry of its own board variant; "newer" means a later build timestamp. A release without an entry for the variant is refused.
2. The app checks that the file is on the server with the announced size, then **hands over to the loader** and restarts.
3. The loader downloads the app into the single app slot and checks size, SHA-256 and the image. The head of the image is written last, so a cut or a wrong hash leaves nothing that starts. It then starts the new app.
4. The app shows what the loader did (an error appears on the card), and marks itself valid after 30 s. After 10 minutes of uptime it becomes the **last good release**.
5. If the web interface files are outdated, the app downloads the `-fs.bin` of the same release, checks its hash and writes it (at most 3 attempts per revision). Until then the card warns "Web interface files are outdated; they will be updated on the next start."
6. About 45 s after the network is up, the app also updates the **loader** and the **TLS certificates** from the same release when they differ (at most 3 loader writes per build).

Status shown on the card: Idle, Checking…, Downloading firmware…, Downloading web interface…, Downloading loader…, Restarting…, Error.

!!! note "One app slot only"
    There is only **one** app slot: the previous version is gone after an update. The loader's retries, the last good release and the loader page replace the old rollback to a second slot.

!!! note "When an update is refused"
    While another update is running, while the device is in flash mode, when there is no loader, or when free memory is too low for the TLS connection (about 32 KB free heap needed). Disable the BT proxy or other services and retry.

### Scheduled check

The check can also run by itself — configured on the **General** page, card **Firmware update** (see [General](general.md#firmware-update)):

| Setting | Description | Default |
|---|---|---|
| Automatic update check | Check GitHub periodically | Off |
| New firmware check time | Time of day (HH:MM, local time) | 01:00 |
| Day of week | Every day, Mon … Sun | Every day |
| Install updates automatically | Install an available release right after the check | Off |

The first check runs about 2 minutes after the network comes up. After that the check runs once per day at the configured time on the configured day (`*` = every day, 1..7 = Mon..Sun), using the device's local time; it waits until the clock is synchronised. A failed check is retried after 1 hour. Only the scheduled check installs by itself, and only if **Install updates automatically** is on.

With Home Assistant, an update entity and an MQTT button "Check for updates" are also available (see [MQTT](mqtt.md)).

## Update from a local file

Card **ESP32 update: local file**: "The app takes no firmware files. The device restarts into the loader, whose page uploads the image." Press **Upload via loader** and confirm. The device restarts into the loader and the browser opens its page, where you choose the app `.bin` or the web files `-fs.bin`. Use the file of your board variant.

Behind the button: `POST /app/boot?label=loader` with the header `X-Confirm: loader`. The app's own `POST /update` accepts only a web files (LittleFS) image; an app image gets `409`.

## Loader and recovery

The **loader** is a small permanent firmware in its own partition. It installs the app and the web files, and it is the safety net when the app does not start. It has its own web page on the same address (English and Russian).

![Loader page: upload, last good release, start the app, Wi-Fi settings](assets/images/wiki/loader-page.png)

| Situation | What the loader does |
|---|---|
| No command, app and web files complete | Starts the app |
| Update from GitHub | Downloads, checks and installs, then starts the app. A failed download is retried 3 times (after 5 and 30 s); if the old app is still complete it starts and reports the error |
| **Upload via loader** | Shows its page and waits 10 minutes for an upload, then starts the old app if it is still complete |
| App or web files missing | Shows its page |
| New app crashed before it confirmed itself | Installs the last good release, once |
| App crashes 5 times without 10 minutes of uptime in between | The app hands over to the loader, which installs the last good release, once. If there is none, or it is the crashing build, the page opens, names the last good build and asks for its file |

The loader page can upload an app `.bin` or a web files `-fs.bin`, install the last good release or the newest release, start the app anyway, and set Wi-Fi. If the loader gets no network address within 60 s it opens an access point `XZG-LOADER-XXXX` (http://192.168.4.1).

!!! tip "Keep your `.bin` files"
    The device keeps no copy of a build you flashed by USB or uploaded yourself. Keep the `.bin` files: after a crash loop the loader can only reinstall a **release** by itself.

A command for the loader counts for one start: after a reset, a power cycle or a USB flash the app starts if it is complete. A power cycle also removes the one-time token of an upload session, so a lost loader page never locks you out.

## USB recovery

If the device does not start at all, flash it over USB — see [Install](install.md#flashing-a-device-over-usb):

- **clean**: write the `-full.bin` of the release at 0x0 (erases the settings);
- **keep the settings**: write each file of `flash.json` at its offset.

After the flash the bootloader starts the loader, which checks the app and the web files and starts the app. On the first start the board is detected again when the settings are empty.
