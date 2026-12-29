# Tools

Restart, backup, factory reset and diagnostics. Firmware updates: [Update & recovery](update.md). Tabs: **System**, **Logs**, **Debug**. The Device card shows the firmware and **loader** versions.

![Tools page, all cards visible](assets/images/wiki/tools-page.png)

## System card

![Tools page, System card with Restart, Factory reset and Select device config buttons](assets/images/wiki/tools-system-card.png)

| Button | Action |
|---|---|
| **Restart** | Reboots the device |
| **Factory reset** | Confirm with "I'm sure". Erases the whole NVS partition (all settings incl. Wi-Fi, MQTT, VPN, passwords) and restarts |
| **Select device config** | Pick your board from the list of known boards |
| LEDs toggle: **Power**, **Mode** | Switch the LEDs; **Mode** shows only if the device has a mode LED |

!!! note
    Factory reset does **not** touch the web files or the Zigbee data in `persist` (paired devices, groups). The Zigbee network parameters are in NVS and are erased. The board is re-detected on the next boot.

A factory reset is also possible with the board button: hold it for 2 s while powering on (on boards that have a button — see [Supported hardware](hardware.md#factory-reset)).

## Settings backup and restore

Card **Settings backup**:

- **Download backup** saves `<deviceId>-backup.json`.
- **Restore from file** accepts such a `.json` file; the device reboots after restore.

The file contains every settings group (hardware, network, system, MQTT, VPN, logs, access, Bluetooth, Zigbee, infrared settings and pins) plus the added Bluetooth devices with their keys. IR presets and devices are not included (use *Export* on the IR page). Restore writes back every group; keys missing from the file are reset to defaults. Maximum restore size is 24 KB; a wrong file gives "not an XZG backup".

If the backup's IP access lists would block your own address, they are switched off on restore ([General](general.md#ip-access-lists)).

!!! warning
    Backups are **not encrypted** and contain passwords and keys in plain text (Wi-Fi, MQTT, VPN, Bluetooth devices). Keep them private. Old backups from the previous firmware are not accepted ([Migration](migration.md)).

## Debug tab

![Debug page /debug: File manager, Crash dump, Partitions cards](assets/images/wiki/debug-page.png)

### File manager

![Debug page, File manager card](assets/images/wiki/debug-file-manager.png)

Browses the `/fs_data` web partition; `/persist` (Zigbee data) is read-only ([API](http_api.md#file-manager-fs)).

- Upload, new folder, download; the usage bar turns red above 90%.
- Small text files (up to 64 KiB, extensions `.txt .json .html .css .js .csv .log .conf .md`) can be previewed in a modal.
- Deleting web files (`.gz .html .css .js .ico .svg`) asks for extra confirmation: it can break the UI until the web files are reinstalled.

### Crash dump

![Debug page, Crash dump card](assets/images/wiki/debug-crash-dump.png)

Shows whether a crash dump is stored, with a summary: panic reason, task, PC, cause, backtrace, ELF SHA and the last reset reason.

- **Download** — saves `coredump.bin` (attach it to bug reports).
- **Report issue** — opens a prefilled GitHub issue with the system details.
- **Clear** — erases the dump (asks for confirmation).

### Partitions

Lists the installed partition table: name, type/subtype, offset, size, and used space or version (`app0` = running firmware, `loader` = loader version and protocol, `littlefs` = web files, `persist` = Zigbee data). A `persist` partition that cannot be mounted shows *corrupt* or *missing*; its data is kept and never formatted automatically. The table and the update flow are explained in [Builds & variants](builds.md#partition-layout).

## Logs

For log viewing and diagnostics see [Logs](logs.md).
