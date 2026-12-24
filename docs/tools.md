# Tools & updates

The **Tools** page holds device maintenance: updates, backup, restart and factory reset. Low-level diagnostics (files, crash dump, partitions) live on the **Debug** tab.

The Tools page has the tabs **System**, **Logs** and **Debug**. Cards of the System tab: **Device**, **System**, **Settings backup**, **Firmware update**, **ESP32 update: local file**. The Device card shows the firmware version and, below it, the version of the **loader**.

![Tools page, all cards visible](assets/images/wiki/tools-page.png){ data-title="Tools page, all cards visible" }

## Firmware update

This updates the gateway's own ESP32 firmware. A badge appears on the Tools menu entry when an update is available.

### From GitHub

The **Firmware update** card checks the official releases of `xyzroe/XZG` (the repository is fixed and not configurable).

![Tools page, Firmware update card](assets/images/wiki/tools-firmware-update-card.png){ data-title="Tools page, Firmware update card" }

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

How it works:

1. The device downloads the release `manifest.json` (schema 2) and takes the entry of its own board variant; "newer" means a later build timestamp. A release without an entry for this variant is refused.
2. The app checks that the file is on the server with the announced size, then **hands over to the loader** and restarts.
3. The loader downloads the app into the single app slot and checks size, SHA-256 and the image. The head of the image is written last, so a cut or a wrong hash leaves nothing that starts. It then starts the new app.
4. The app shows what the loader did (an error appears on the card), and marks itself valid after 30 s. After 10 minutes of uptime it becomes the **last good release**.
5. If the web interface files are outdated, the app downloads the `-fs.bin` of the same release, checks its hash and writes it (at most 3 attempts per revision). Until then the card warns "Web interface files are outdated; they will be updated on the next start."
6. About 45 s after the network is up, the app also updates the **loader** and the **TLS certificates** from the same release when they differ (at most 3 loader writes per build).

Status shown on the card: Idle, Checking…, Downloading firmware…, Downloading web interface…, Downloading loader…, Restarting…, Error.

!!! note
    There is only **one** app slot: the previous version is gone after an update. The loader's retries, the last good release and the loader page replace the old rollback to a second slot.

!!! note
    The update is refused when another update is running, when the device is in flash mode, when there is no loader, or when free memory is too low for the TLS connection (about 32 KB free heap needed).

### Scheduled / automatic check

On the **General** page, card **Firmware update**:

| Setting | Description | Default |
|---|---|---|
| Automatic update check | Check GitHub periodically | Off |
| New firmware check time | Time of day (HH:MM, local time) | 01:00 |
| Day of week | Every day, Mon … Sun | Every day |
| Install updates automatically | Install an available release right after the check | Off |

The first check runs about 2 minutes after the network comes up. After that the check runs once per day at the configured time on the configured day (`*` = every day, 1..7 = Mon..Sun), using the device's local time; it waits until the clock is synchronised. A failed check is retried after 1 hour. Only the scheduled check installs by itself, and only if **Install updates automatically** is on.

With Home Assistant, an update entity and an MQTT button "Check for updates" are also available (see [MQTT](mqtt.md)).

### From a local file

Card **ESP32 update: local file**: "The app takes no firmware files. The device restarts into the loader, whose page uploads the image." Press **Upload via loader** and confirm. The device restarts into the loader and the browser opens its page, where you choose the app `.bin` or the web files `-fs.bin`. Use the file of your board variant.

Behind the button: `POST /app/boot?label=loader` with the header `X-Confirm: loader`. The app's own `POST /update` accepts only a web files (LittleFS) image; an app image gets `409`.

## Loader and recovery

The **loader** is a small permanent firmware in its own partition. It installs the app and the web files, and it is the safety net when the app does not start. It has its own web page on the same address (English and Russian).

| Situation | What the loader does |
|---|---|
| No command, app and web files complete | Starts the app |
| Update from GitHub | Downloads, checks and installs, then starts the app. A failed download is retried 3 times (after 5 and 30 s); if the old app is still complete it starts and reports the error |
| **Upload via loader** | Shows its page and waits 10 minutes for an upload, then starts the old app if it is still complete |
| App or web files missing | Shows its page |
| New app crashed before it confirmed itself | Installs the last good release, once |
| App crashes 5 times without 10 minutes of uptime in between | The app hands over to the loader, which installs the last good release, once. If there is none, or it is the crashing build, the page opens, names the last good build and asks for its file |

The loader page can upload an app `.bin` or a web files `-fs.bin`, install the last good release or the newest release, start the app anyway, and set Wi-Fi. If the loader gets no network address within 60 s it opens an access point `XZG-LOADER-XXXX` (http://192.168.4.1).

!!! tip
    The device keeps no copy of a build you flashed by USB or uploaded yourself. Keep the `.bin` files: after a crash loop the loader can only reinstall a **release** by itself.

A command for the loader counts for one start: after a reset, a power cycle or a USB flash the app starts if it is complete. A power cycle also removes the one-time token of an upload session, so a lost loader page never locks you out.

## Radio firmware and flash mode

!!! warning
    **Flashing the radio (Zigbee/Thread chip) firmware is not available inside this firmware.** The updater above only updates the ESP32. The radio firmware version is shown in the status (and as MQTT sensor "Radio firmware").

The **Serial** page has a **Flash Mode** button that puts the radio chip into its bootloader. You then write the radio firmware with an external flasher tool. See [Serial & Zigbee](serial-zigbee.md). While in flash mode GitHub updates are refused.

!!! note "UNVERIFIED"
    The exact end-user flashing procedure is not confirmed from the code.

## Settings backup and restore

Card **Settings backup**:

- **Download backup** saves `<deviceId>-backup.json`.
- **Restore from file** accepts such a `.json` file; the device reboots after restore.

The file contains the hardware, system, network, MQTT, VPN and log settings. Keys missing from the file are reset to defaults. Maximum restore size is 24 KB; a wrong file gives "not an XZG backup".

!!! warning
    Backups are **not encrypted** and contain passwords and keys (Wi-Fi, MQTT, VPN). Keep them private.

## System card



| Button | Action |
|---|---|
| **Restart** | Reboots the device (a "please wait" dialog follows) |
| **Factory reset** | Confirm with "I'm sure" ("This will erase ALL settings."). Erases the whole NVS partition (all settings incl. Wi-Fi, MQTT, VPN, passwords) and restarts |
| **Select device config** | Pick your board from the list of known boards |
| LEDs toggle: **Power**, **Mode** | Switch the LEDs; **Mode** shows only if the device has a mode LED |

A factory reset is also possible with the board button: hold it for 2 s while powering on (on boards that have a button). The NVS partition is erased and the device restarts.

!!! note
    Factory reset does **not** touch the web files or the Zigbee data in `persist` (paired devices, groups). The Zigbee network parameters are in NVS and are erased.

## Debug tab

| System tab | Debug tab |
|---|---|
| Device, System, Settings backup, Firmware update, local file update | File manager, Crash dump, Partitions |

- **File manager** – browse, upload, view and delete files in the web file system; create folders. Deleting web interface files can break the UI until the web files are installed again. The `persist` partition (Zigbee data) is shown read-only.
- **Crash dump** – shows the last reset reason and crash details; **Download**, **Report issue**, **Clear**. Decoding needs the ELF file of the same build.
- **Partitions** – the installed partition table with type/subtype, offset, size and use (used space, or the version for `app0` and `loader`). A broken `persist` partition is flagged: "persist storage corrupt: Zigbee data not saved". It is never formatted automatically, the data is kept.

For log viewing and diagnostics see [Logs](logs.md).
