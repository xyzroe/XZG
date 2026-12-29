# Tools

The **Tools** page holds device maintenance: restart, backup, factory reset and diagnostics. Firmware updates have their own page: [Update & recovery](update.md).

The Tools page has the tabs **System**, **Logs** and **Debug**. Cards of the System tab: **Device**, **System**, **Settings backup**, **Firmware update**, **ESP32 update: local file**. The Device card shows the firmware version and, below it, the version of the **loader**.

![Tools page, all cards visible](assets/images/wiki/tools-page.png)

## System card

![Tools page, System card with Restart, Factory reset and Select device config buttons](assets/images/wiki/tools-system-card.png)

| Button | Action |
|---|---|
| **Restart** | Reboots the device (a "please wait" dialog follows) |
| **Factory reset** | Confirm with "I'm sure" ("This will erase ALL settings."). Erases the whole NVS partition (all settings incl. Wi-Fi, MQTT, VPN, passwords) and restarts |
| **Select device config** | Pick your board from the list of known boards |
| LEDs toggle: **Power**, **Mode** | Switch the LEDs; **Mode** shows only if the device has a mode LED |

!!! note
    Factory reset does **not** touch the web files or the Zigbee data in `persist` (paired devices, groups). The Zigbee network parameters are in NVS and are erased. The board is re-detected on the next boot.

A factory reset is also possible with the board button: hold it for 2 s while powering on (on boards that have a button — see [Supported hardware](hardware.md#factory-reset)).

## Settings backup and restore

Card **Settings backup**:

- **Download backup** saves `<deviceId>-backup.json`.
- **Restore from file** accepts such a `.json` file; the device reboots after restore.

The file contains every settings group: hardware, network, system, MQTT, VPN, logs, access (web login and IP lists), Bluetooth, Zigbee and infrared (settings and pins), plus the added Bluetooth devices **with their keys in plain text** (keep the file private). IR presets and devices are not included (use *Export* on the IR page). Restore writes back every group; keys missing from the file are reset to defaults. Maximum restore size is 24 KB; a wrong file gives "not an XZG backup".

If the backup's IP access lists would block your own address, the restore still happens but the IP lists are switched off automatically ([General](general.md#ip-access-lists)), and a note is shown.

!!! warning
    Backups are **not encrypted** and contain passwords and keys (Wi-Fi, MQTT, VPN). Keep them private. Old backups from the previous firmware are not accepted ([Migration](migration.md)).

## Debug tab

| System tab | Debug tab |
|---|---|
| Device, System, Settings backup, Firmware update, local file update | File manager, Crash dump, Partitions |

![Debug page /debug: File manager, Crash dump, Partitions cards](assets/images/wiki/debug-page.png)

### File manager

![Debug page, File manager card](assets/images/wiki/debug-file-manager.png)

A browser for the `/fs_data` LittleFS web partition; the `/persist` partition (Zigbee data) is listed read-only (`/fs/list`, `/fs/put`, `/fs/mkdir`, `/fs/del`, `/fs/get` endpoints):

- Breadcrumb navigation, a usage bar ("X used of Y (Z free)", red above 90%), and **Upload** (with progress bar), **New folder**, **Refresh** buttons.
- Files can be downloaded, and small text files (up to 64 KiB, extensions `.txt .json .html .css .js .csv .log .conf .md`) can be previewed in a modal.
- Deleting web files (`.gz .html .css .js .ico .svg`) asks for an extra confirmation. Deleting web interface files can break the UI until the web files are installed again.

### Crash dump

![Debug page, Crash dump card](assets/images/wiki/debug-crash-dump.png)

Shows whether a crash dump is stored — "No crash dump saved" or "Crash dump present, X KB" — with a summary: panic reason, task, PC, cause, backtrace, ELF SHA and the last reset reason.

- **Download** — saves `coredump.bin` (attach it to bug reports).
- **Report issue** — opens a prefilled GitHub issue with the system details.
- **Clear** — erases the dump (asks for confirmation).

### Partitions

Lists the installed partition table: name, type/subtype, offset, size, and used space or version (`app0` = running firmware, `loader` = loader version and protocol, `littlefs` = web files, `persist` = Zigbee data). A `persist` partition that cannot be mounted shows *corrupt* or *missing*; its data is kept and never formatted automatically. The table and the update flow are explained in [Builds & variants](builds.md#partition-layout).

There is no second app slot any more, so the former *Firmware slots* card and its *Boot from this* button are gone.

## Logs

For log viewing and diagnostics see [Logs](logs.md).
