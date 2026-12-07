# Migrating from the old Arduino-based XZG firmware

This page is for devices that run the old Arduino-based XZG firmware and are moved to this ESP-IDF firmware.

!!! note
    The over-the-air **migration bridge** described here comes from the firmware repository's pull request #8. At the time of writing it is not yet part of a release, so the download location and some details will be added at release.

## What the bridge is

The migration bridge is a small, separate firmware (project `xzg_bridge`). It is not part of the normal firmware build, and the new firmware contains no migration code. You upload the bridge to the old device like an ordinary firmware update. The bridge then does all the work:

1. Checks the device (chip, 4 MB flash, old partition layout). If the check fails it reports "precheck failed: nothing written" and the old firmware stays.
2. Reads the old settings and writes them in the format of the new firmware.
3. Connects to the network, downloads the release manifest and the new firmware from GitHub, and verifies size and SHA-256.
4. Shows a 30 s countdown that you can cancel.
5. Writes the new partition table, bootloader and firmware, then restarts into the new firmware.

Because the bridge replaces the partition table and the bootloader itself, **no USB flash is needed** for supported devices.

## Supported and tested devices

The bridge supports only ESP32 boards with 4 MB flash and the partition layout of the old Arduino-based XZG firmware. Boards with other flash sizes or layouts are refused by the precheck. Hardware tests (ESP32-D0WD-V3, 4 MB, Ethernet LAN8720):

| Board | Old firmware version | Result |
|---|---|---|
| Olizig | 20240914 | Migrated |
| Olizig | 20261115 | Migrated |
| UZG-01 | 20240914 | Migrated |
| UZG-01 | 20261115 | Migrated |

Not tested: other old versions, other boards, Wi-Fi-only boards, flash sizes other than 4 MB, ESP32-Solo, secure boot / flash encryption, and the legacy auto-install option. A run against a real GitHub release had not been done in these tests (a local test server was used).

## Prerequisites

- A device running the old XZG firmware on the supported layout (see above), reachable in its old web interface.
- The device must reach the internet over HTTPS (github.com and its download CDN). Ethernet is the tested path.
- Time is set automatically (SNTP); TLS needs it. NTP servers from the old settings are used, otherwise `pool.ntp.org`.
- **Stable power.** Do not power off after the countdown ends.
- Note down what is not carried over (see below), especially the hostname and your Home Assistant / MQTT entities.

## Procedure

1. Get the bridge `.bin`. *Download location: details will be added at release.*
2. In the **old** web interface use the normal firmware update and upload the bridge `.bin`. The device restarts into the bridge.
3. Open `http://<device IP>/` (same IP as before). The page "XZG migration bridge" shows State, Network, Download progress, Message, Firmware, Plan and the imported settings (secrets are masked as `***`). It refreshes every 2 s.
![Bridge status page during the check, with State, Network, Plan and imported settings](assets/images/wiki/migration-bridge-status.png){ data-title="Bridge status page during the check, with State, Network, Plan and imported settings" }
4. The bridge checks the download (the manifest and the firmware file are probed without writing to flash). On failure it retries 3 times, 30 s apart.
5. A **30 s countdown** starts: "Point of no return in N s - cancel now to keep the old firmware". Press **Cancel** to boot back to the old firmware with nothing changed.
![Bridge status page during the countdown with the Cancel button](assets/images/wiki/migration-bridge-countdown.png){ data-title="Bridge status page during the countdown with the Cancel button" }
6. After the countdown it is the **point of no return**: "do not power off". The firmware is downloaded and written, the old settings are erased from NVS, and the device restarts. The final step can take up to about 1 minute.
7. The device restarts several times. When the new firmware answers on the old IP, open its web interface and follow "After the migration".

If the device has no IP within 60 s, the bridge opens an open access point `XZG-BRIDGE-XXXX` (192.168.4.1). Connect to it to see the bridge page.

During the bridge phase the device may look dead (no old web interface). *How the LEDs behave during migration: details will be added at release.*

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
| Network, manifest or download failure, wrong checksum, bad image before staging | Retries 3 times, then reports FAILED. The old firmware boots, nothing changed. |
| You press Cancel in the countdown | Old firmware boots, nothing changed. |
| Failure after the point of no return | The old firmware is gone. The device stays on the bridge page; a restart retries without countdown. |
| Power loss during download or the early steps | The bridge starts again and continues. |
| Power loss in a few very short moments of the final write (well under one second) | The device may not boot; it then needs a USB flash. See [Install](install.md). |
| New firmware crashes in its first ~30 s | The bridge tries the main firmware again (up to 2 times). |
| Crashes twice | Recovery page "main firmware failed to start twice; recovery mode" with buttons to download and reinstall the main firmware (about 40 s) or try again. |

A USB flash without erasing NVS keeps the imported settings. **Going back to the old firmware after a completed migration is not possible with the bridge**, because the old firmware and its settings are erased.

## Limits

- Only the supported partition layout, 4 MB flash, ESP32 (not Solo), no secure boot / flash encryption.
- Only the combinations in the table above were hardware-tested.
- The unavoidable power-loss window described above exists.
- Needs working internet access from the device.

## Old and new firmware compared

| Area | Old firmware | This firmware |
|---|---|---|
| Hostname | `xzg.local` | `<device-id>.local`, e.g. `XZG-1A2B.local`. Device ID defaults to the last two MAC bytes. |
| Hardware config | `configHw.json`, edited in a file browser | No `configHw.json` and no file browser. Hardware is stored in NVS and edited on the **Hardware** page, with board autodetect and "Re-run autodetect". |
| LEDs | Power, Mode and Zigbee LED | Only Power and Mode LED. No Zigbee LED. |
| Factory reset | Hold the button at power-up | Hold the button for 2 s at power-up (erases NVS), or use the **Tools** page. |
| Button | Mode change, factory reset | At boot: hold 2 s = factory reset. While running: click = LEDs off until reboot; hold 3-5 s = network/USB mode; hold 5 s or longer = BSL. |
| Radio firmware flashing | From a URL or file in the firmware | Not in the firmware; use XZG-MT in the browser (MT page). |
| Update schedule | Hour / day auto-install | Automatic check at a set time and weekday, with optional automatic install (see [Tools & updates](tools.md#scheduled-automatic-check)). |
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
- SPI Ethernet (W5500).
- Spinel / CPC / Z-Wave probes.
- mDNS serial services (`_zigstar_gw`).
- Importing old backup files (*Restore* accepts only backups created by this firmware). Old *settings* are imported by the migration bridge instead.

!!! note
    The "not yet available" list comes from the project's port-scope notes, which are partly outdated (login, captive portal and GitHub update now exist). Items may be added later.

## New in this firmware

Access control and firewall, WireGuard, netlog sinks, BT proxy, crash dump and firmware slots, backup/restore, captive portal and the MT bridge. See [Features](features.md).
