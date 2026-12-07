# Migrating from the old XZG / UZG firmware

This page is for devices that run the old Arduino-based XZG (or UZG) firmware and are moved to this ESP-IDF firmware.

!!! warning
    There is **no automatic migration**. The old firmware stores each configuration in its own NVS namespace; this firmware keeps everything in a single namespace as one JSON block per configuration. The old settings are not read, so you must re-enter them by hand.

Also, old backup and config files cannot be imported. **Restore** accepts only a backup created by this firmware (format `xzg-backup`); anything else is rejected with "not an XZG backup". See [Tools & updates](tools.md#settings-backup-and-restore).

## Before you flash: note down

Open the old Web UI and write down (or screenshot) the following. You cannot get it back afterwards.

- [ ] Device name / hostname
- [ ] Wi-Fi SSID and password
- [ ] Static IP settings (IP, mask, gateway, DNS) if you do not use DHCP
- [ ] Time zone and NTP server
- [ ] MQTT broker, port, user, password, base topic and publish interval
- [ ] WireGuard (VPN) settings: addresses, port, private key, peer public key, endpoint, pre-shared key
- [ ] Web login user and password (if enabled)
- [ ] Zigbee/serial settings: socket port, baud rate, mode (network or USB)
- [ ] Which board you have (to pick it manually if autodetect does not match)
- [ ] Your Zigbee2MQTT / ZHA / Home Assistant connection settings that point to the device

!!! note
    Keep the Zigbee network settings of your coordinator software (PAN ID, extended PAN ID, network key, channel) in the Zigbee2MQTT / ZHA configuration and back them up there. The coordinator itself is not changed by the migration.

## Flashing

- Release assets of this firmware are `XZG_esp-idf.bin` (application), `littlefs.bin` (web UI) and `manifest.json`. Old releases used `XZG_<ver>.full.bin` / `.ota.bin`.
- No merged `full.bin` and no bootloader / partition table are published with a release. The partition layout differs from the old firmware, so a first install needs a USB flash of the full build output (bootloader, partition table, otadata, application, web UI image).
- Whether an OTA update from the old Arduino firmware to this one works is **not confirmed** (UNVERIFIED). Plan for a USB flash.
- An erased flash makes the board autodetect run again. With non-empty NVS the saved board is reused.

See also [Install](install.md).

## After flashing: re-enter

1. Connect Ethernet, or join the open `XZG-XXXX` access point that appears after about 60 s without a network, then open `http://<device-id>.local/` (or the IP from your router). See [Network](network.md).
2. **Hardware**: check the detected board, confirm or choose another one, or set pins manually. See [Hardware & LEDs](hardware.md).
3. **Network**: Wi-Fi (disabled by default), static IP, access point settings. Ethernet is enabled by default.
4. **General**: Device ID, time zone / NTP.
5. **UARTs**: radio role (Z-Stack / EZSP / raw), ports and baud rate. See [Serial & Zigbee](serial-zigbee.md).
6. **MQTT / Home Assistant / HOMEd**: see [MQTT & Home Assistant](mqtt.md).
7. **VPN**: WireGuard keys and addresses, see [VPN](VPN.md).
8. **Login**: web login is **off** by default and needs a password to be set first. See [Web interface](web-interface.md). The old default `admin` / `admin` no longer applies; there is no default password.

After setup, create a new backup in **Tools** so the next move is easy.

## What changed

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
- Spinel / CPC / Z-Wave probes; EZSP is only partly tested on hardware.
- mDNS serial services (`_zigstar_gw`).
- Importing old backups or settings.

!!! note
    The "not yet available" list comes from the project's port-scope notes, which are partly outdated (login, captive portal and GitHub update now exist). Items may be added later.

## New in this firmware

Access control and firewall, WireGuard, netlog sinks, BT proxy, crash dump and firmware slots, backup/restore, captive portal and the MT bridge. See [Features](features.md).
