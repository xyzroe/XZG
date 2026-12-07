# Tools & updates

The **Tools** page holds device maintenance: updates, backup, restart and factory reset. Low-level diagnostics (files, crash dump, firmware slots) live on the separate **Debug** page.

The Tools page has a **System** tab. Its cards: **Device**, **System**, **Settings backup**, **Firmware update**, **ESP32 update: local file**.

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
| Last check | Time of last check, or "never" |
| **Check** | Look for a newer release |
| **Install** | Enabled only when an update is available. Asks "Install version {{v}}? The device will download it and restart." |
| **Releases and versions…** | List of releases (pre-releases are tagged); lets you pick another or older version |
| Release notes | Link to the notes |

How it works:

1. The device downloads the release `manifest.json` and compares its timestamp with the running build; "newer" means a later timestamp.
2. The firmware image is downloaded and its SHA-256 is checked against the manifest.
3. The device switches to the new slot and reboots.
4. If the web interface files are outdated after boot, the device downloads `littlefs.bin` of the same release and writes it. This starts about 10 s after the network is up and is retried a limited number of times. Until then the card warns "Web interface files are outdated; they will be updated on the next start."

Status shown on the card: Idle, Checking…, Downloading firmware…, Downloading web interface…, Restarting…, Error.

!!! note
    The update is refused when another update is running, when the device is in flash mode, or when free memory is too low for the TLS connection (about 32 KB free heap needed).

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

Card **ESP32 update: local file**: choose a `.bin` with **Select firmware file…** and press **Install**.

The type is detected automatically, so one box accepts both the **firmware** image and a **LittleFS (web interface)** image. Anything else fails with "Unknown image". On success the device restarts. Only one update can run at a time (a second one gets "update running").

### Rollback

A new firmware is marked valid after the web server has run for 30 s; otherwise the bootloader returns to the previous slot. You can also switch manually on the Debug page (see below).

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
    Factory reset does **not** touch files in the LittleFS filesystem (web interface, uploaded files).

## Tools vs Debug page

| Tools | Debug |
|---|---|
| Device, System, Settings backup, Firmware update, local file update | File manager, Crash dump, Firmware slots |

The Debug page:

- **File manager** – browse, upload, view and delete files in LittleFS; create folders. Deleting web interface files can break the UI until the filesystem is flashed again.
- **Crash dump** – shows the last reset reason and crash details; **Download**, **Report issue**, **Clear**. Decoding needs the ELF file of the same build.
- **Firmware slots** – shows the two app slots (running / next boot / empty, version, build date). **Boot from this** switches slot and restarts, handy to roll back to the previous firmware.

For log viewing and diagnostics see [Logs](logs.md).
