# Migrating from the old Arduino-based XZG firmware

This page is for devices that run the old Arduino-based XZG firmware (or an early ESP-IDF build with two app slots) and are moved to the current XZG firmware.

!!! note
    The release asset of the bridge is `xzg-bridge-esp32-<tag>.bin`, published next to the firmware files of a release. Devices on the old firmware are offered the bridge as a normal update. The migration from a real GitHub release has been tested on one ESP32 4 MB board.

## What the bridge is

The old firmware cannot be updated over the air to this firmware: the app format and the partition table differ. The **migration bridge** is a small, separate firmware for ESP32. You upload it to the old device like an ordinary firmware update. It then:

1. Checks the device: chip, flash size and the installed partition table. An unknown table is refused, the old firmware starts again.
2. Reads the old settings and writes them in the format of the new firmware.
3. Connects to the network, downloads the release manifest and checks all files of the release (sizes, SHA-256) without writing them.
4. Shows a **30 s countdown** that you can cancel.
5. Installs the permanent [loader](update.md#loader-and-recovery) and the certificates, prepares the `persist` partition, then writes the new bootloader and partition table.
6. Restarts into the loader, which downloads and installs the app and the web interface files of the same release.

Because the bridge replaces the partition table and the bootloader itself, **no USB flash is needed** for supported devices.

## Supported and tested devices

| Old firmware / table | Flash | How |
|---|---|---|
| Old Arduino XZG (releases 20240914, 20241001, 20261115) | 4 MB | bridge, tested on hardware |
| Old Arduino XZG | 8 / 16 MB | bridge, **only simulated** |
| Early ESP-IDF builds with two app slots (ESP32) | 4 / 8 / 16 MB | bridge; the 16 MB path is tested on hardware. Settings stay as they are, nothing is imported |
| Early ESP-IDF build with one app slot (`4mb_zb`) or ESP32-S3 | any | no bridge (the bridge is ESP32 only): USB flash, see [Install](install.md) |

The new layout is chosen for the real flash size of the chip. Hardware tests of the Arduino path: Olizig and UZG-01 with the old releases 20240914 and 20261115 (ESP32, 4 MB, Ethernet).

Not tested: other old versions and boards, Wi-Fi-only boards, a real ESP32-SOLO-1 (one CPU core: the bridge takes the `esp32-4mb-solo` build, or refuses before it writes anything when the release has none), secure boot / flash encryption (refused).

## Prerequisites

- A device running the old firmware on a supported layout (see above), reachable in its old web interface.
- The device must reach the internet over HTTPS (github.com and its download CDN). Ethernet is the tested path.
- Time is set automatically (SNTP); TLS needs it.
- **Stable power.** Do not power off after the countdown ends.
- Note down what is not carried over (see below), especially the hostname and your Home Assistant / MQTT entities.
- Zigbee devices paired to an **old XZG_esp-idf build** with the local coordinator: the new `persist` partition starts blank, so they must be paired again. Remove them from the network first.

## Procedure

1. Download `xzg-bridge-esp32-<tag>.bin` from the release.
2. In the **old** web interface use the normal firmware update and upload the bridge `.bin`. The device restarts into the bridge, on the same address.
   From the command line (early ESP-IDF builds take the raw file as the request body):
   `curl -H "Content-Type: application/octet-stream" -H "Expect:" --data-binary @xzg-bridge-esp32-<tag>.bin http://<device-ip>/update`
3. Open `http://<device IP>/` (reload the page of the old firmware if needed). The bridge page shows the steps, the check of the files, the facts of the plan (chip, flash size, table found, new layout) and a log. Check that the layout fits the chip (for example `flash 16 MB, layout 16 MB`).
4. A **30 s countdown** follows, with *Cancel, keep the old firmware*. Cancel restarts the old firmware with nothing changed.
5. After the countdown the migration runs by itself. The page can stay open: it follows the loader and ends with *Migration done* and a button that opens the new firmware.

![Bridge page: countdown, loader download, loader at work, done](assets/images/wiki/migration-bridge-status.png)

If the device has no IP within 60 s, the bridge opens an open access point `XZG-BRIDGE-XXXX` (192.168.4.1). Connect to it to see the bridge page.

During the bridge phase the old web interface is gone; the bridge page is the only interface.

## Duration

In the tests the whole migration (upload of the bridge until the new firmware answered) took about 2 to 5 minutes (132-288 s) with a local test server. Real download time from GitHub depends on your connection. The 30 s countdown is included.

## What is imported

| Area | Imported |
|---|---|
| Network | Wi-Fi (enable, SSID, password, DHCP / static IP, mask, gateway, DNS); Ethernet (enable, DHCP / static); NTP servers; web login (disable, user, password); firewall (enable, IP, mask) |
| System | LED USB / power disable, time zone, night mode (start / end hour), work mode (network / USB) |
| MQTT | Enable, server, port, user, password, topic, update interval, discovery, reconnect interval. New options (HOMEd) start off, Home Assistant prefix `homeassistant`. |
| VPN (WireGuard) | Local and endpoint settings, keys, allowed IP, default route, pre-shared key. Keepalive defaults to 25. |
| Hardware | Board name, Ethernet pins / PHY / clock, UART pins, baud rate, TCP port, UART role set to Z-Stack, LED and button pins, temperature offset |

If the old board name is known, it is applied. For old generic `Multi_<n>` boards the bridge matches the pins against known boards: one match is applied automatically; several matches are shown as a pick list on the **Hardware** page that you must confirm; none means you choose the board manually.

## What is NOT imported

- **Hostname / Device ID.** The new firmware derives the Device ID from the MAC (for example `XZG-1A2B`). The name `<device-id>.local` and the default MQTT topic may differ. (The MQTT topic you configured is carried over.)
- Automatic-update settings of the old firmware, Zigbee role / firmware fields, Wi-Fi power / mode and IPv6, log refresh, and all Home Network (`hn*`) settings.
- Files in the old file system other than the hardware config.
- Old backup files (still not accepted by *Restore*).
- Temperature readings may differ slightly after migration (sensor noise).

The import runs once. If you cancel in the countdown, nothing is written and the next run imports again.

## After the migration

- **IP:** the same Ethernet IP as before (DHCP or static as imported). A DHCP reservation tied to the old hostname may not match.
- **Name:** open `http://<device-id>.local/` or the IP.
- **Re-check:** **Hardware** (board, especially after a pick list), **Network**, **General** (Device ID, time zone), **UARTs** (role, baud), **MQTT**, **VPN**, web login. See [Hardware & LEDs](hardware.md), [Network](network.md), [Serial & Zigbee](serial-zigbee.md), [MQTT & Home Assistant](mqtt.md), [VPN](VPN.md).
- A device that was in USB work mode keeps the TCP socket closed until you set the UART *Port* back to `Network`.
- Home Assistant: delete the old entities and let the new discovery entities appear.
- Create a new backup in **Tools** afterwards.

## If something goes wrong

| Situation | Result |
|---|---|
| Unknown table, unknown bootloader, full NVS, network or download failure before the countdown ends | Nothing is written. The old firmware starts again. |
| You press Cancel in the countdown | Old firmware boots, nothing changed. |
| Reset, crash or power cut after the countdown | The old firmware is gone, but every step is repeated from the flash content: the bridge continues by itself, or its page shows *Try again*. Failed downloads are repeated with a fresh manifest. |
| Power cut in the final write of bootloader and partition table (measured 0.2-0.6 s) | The device may not boot; it then needs a USB flash. See [Install](install.md). |
| Power cut while the loader installs the app | The loader repeats the install. |

USB recovery: flash the `-full.bin` of the release at 0x0 (erases the settings), or each file of `flash.json` at its offset (keeps the imported settings). **Going back to the old firmware after a completed migration is not possible with the bridge.**

## Limits

- ESP32 only, no secure boot / flash encryption.
- Only the combinations in the table above were tested on hardware.
- The short power-loss window described above exists.
- Needs working internet access from the device.

## Old and new firmware compared

| Area | Old firmware | This firmware |
|---|---|---|
| Hostname | `xzg.local` | `<device-id>.local`, e.g. `XZG-1A2B.local`. Device ID defaults to the last two MAC bytes. |
| Hardware config | `configHw.json`, edited in a file browser | No `configHw.json`. Hardware is stored in NVS and edited on the **Hardware** page, with board autodetect and "Re-run autodetect". |
| LEDs | Power, Mode and Zigbee LED | Only Power and Mode LED. No Zigbee LED. |
| Factory reset | Hold the button at power-up | Hold the button for 2 s at power-up (erases NVS), or use the **Tools** page. |
| Button | Mode change, factory reset | At boot: hold 2 s = factory reset. While running: click = LEDs off until reboot; hold 3-5 s = network/USB mode; hold 5 s or longer = BSL. |
| Radio firmware flashing | From a URL or file in the firmware | Not in the firmware; use XZG-MT in the browser (MT page). |
| Update schedule | Hour / day auto-install | Automatic check at a set time and weekday, with optional automatic install (see [Tools & updates](update.md#scheduled-check)). |
| Access | Default `admin` / `admin` | Login off by default; access lists available. |

### MQTT

All topics and payloads changed.

- Availability moved from `<id>/avty` to `<topic>/status`. The base topic defaults to `XZG`, not the device ID.
- `<topic>/state` has different JSON keys.
- Commands are no longer a JSON `{"cmd": ...}` message; each command has its own topic `<topic>/cmd/<name>`.
- The old `/io/*` status topics are gone.
- Home Assistant discovery uses a new topic scheme and a new entity list (including a "Firmware update" entity). Delete the old entities in Home Assistant, then let the new ones appear. HOMEd is supported.

Details and the full list: [MQTT & Home Assistant](mqtt.md). Update your automations and dashboards accordingly.

### HTTP API

The single `/api` endpoint remains, but the old action tables are obsolete. Page and command IDs changed, several commands were removed (radio flashing, log clearing, NVRAM erase, Zigbee LED toggle), and requests now require authentication when login is on. Scripts written for the old API must be checked against [HTTP API](http_api.md).

### Zigbee2MQTT / ZHA

- Zigbee2MQTT: `tcp://<ip>:6638`; ZHA: `socket://<ip>:6638`.
- mDNS discovery: service `_xzg._tcp` on the new hostname. Old `xzg.local` / `mdns://xzg` entries must be updated.
- EZSP boards can use a different baud rate (for example 921600 on Sonoff Dongle-M).

## Not yet available

Compared with the old firmware:

- Radio firmware flashing from a URL or file inside the firmware (use XZG-MT at `/mt`).
- Husarnet (dropped).
- Ethernet-to-Wi-Fi failover at runtime and the Wi-Fi TX power setting.
- Spinel / CPC / Z-Wave probes.
- mDNS serial services (`_zigstar_gw`).
- Importing old backup files (*Restore* accepts only backups created by this firmware). Old *settings* are imported by the migration bridge instead.

!!! note
    The "not yet available" list comes from the project's port-scope notes, which are partly outdated (login, captive portal and GitHub update now exist). Items may be added later.

## New in this firmware

Local Zigbee coordinator with device pages and OTA for end devices, the loader with recovery, access control and firewall, WireGuard, netlog sinks, BT proxy, crash dump, backup/restore, captive portal and the MT bridge. See [Features](features.md).
