# Migrating from the old Arduino-based XZG firmware

For devices on the old Arduino-based XZG firmware or an early ESP-IDF build with two app slots.

## What the bridge is

The app format and partition table changed, so a direct OTA update is impossible. The **migration bridge** (`xzg-bridge-esp32-<tag>.bin`, in every release; old devices are offered it as a normal update) is a small ESP32 firmware you upload like an ordinary update. It then:

1. Checks chip, flash size and partition table; an unknown table is refused and the old firmware starts again.
2. Converts the old settings.
3. Downloads the release manifest and verifies all files (size, SHA-256) without writing.
4. Shows a **30 s countdown** that you can cancel.
5. Installs the [loader](update.md#loader-and-recovery) and certificates, prepares `persist`, then writes the new bootloader and partition table.
6. Restarts into the loader, which installs the app and web files of the same release.

**No USB flash is needed** on supported devices.

## Supported and tested devices

| Old firmware / table | Flash | How |
|---|---|---|
| Old Arduino XZG (releases 20240914, 20241001, 20261115) | 4 MB | bridge, tested on hardware |
| Old Arduino XZG | 8 / 16 MB | bridge, **only simulated** |
| Early ESP-IDF builds with two app slots (ESP32) | 4 / 8 / 16 MB | bridge; the 16 MB path is tested on hardware. Settings stay as they are, nothing is imported |
| Early ESP-IDF build with one app slot (`4mb_zb`) or ESP32-S3 | any | no bridge (the bridge is ESP32 only): USB flash, see [Install](install.md) |

The new layout matches the real flash size. Arduino path tested on Olizig and UZG-01 (releases 20240914, 20261115; ESP32 4 MB, Ethernet).

Not tested: other versions and boards, Wi-Fi-only boards, a real ESP32-SOLO-1 (the bridge takes `esp32-4mb-solo`, or refuses before writing if the release has none). Secure boot / flash encryption is refused.

## Prerequisites

- Supported layout (above), old web interface reachable.
- HTTPS access to github.com and its download CDN (Ethernet is the tested path).
- **Stable power.** Do not power off after the countdown ends.
- Note down what is [not imported](#what-is-not-imported), especially the hostname and Home Assistant / MQTT entities.
- Devices paired to the local coordinator of an **early ESP-IDF build** must be paired again (`persist` starts blank). Remove them from the network first.

## Procedure

1. Download `xzg-bridge-esp32-<tag>.bin` from the release.
2. Upload it with the firmware update of the **old** web interface. The device restarts into the bridge on the same address.
   Command line (early ESP-IDF builds take the raw file as body):
   `curl -H "Content-Type: application/octet-stream" -H "Expect:" --data-binary @xzg-bridge-esp32-<tag>.bin http://<device-ip>/update`
3. Open `http://<device IP>/`. Check that the layout fits the chip (e.g. `flash 16 MB, layout 16 MB`).
4. **30 s countdown**: *Cancel, keep the old firmware* restarts the old firmware unchanged.
5. The migration then runs by itself; the page ends with *Migration done* and a link to the new firmware.

![Bridge page: countdown, loader download, loader at work, done](assets/images/wiki/migration-bridge-status.png)

Without an IP within 60 s the bridge opens an open AP `XZG-BRIDGE-XXXX` (192.168.4.1) with its page.

## Duration

About 2-5 minutes in tests (local server, countdown included); GitHub download time depends on your connection.

## What is imported

| Area | Imported |
|---|---|
| Network | Wi-Fi (enable, SSID, password, DHCP / static IP, mask, gateway, DNS); Ethernet (enable, DHCP / static); NTP servers; web login (disable, user, password); firewall (enable, IP, mask) |
| System | LED USB / power disable, time zone, night mode (start / end hour), work mode (network / USB) |
| MQTT | Enable, server, port, user, password, topic, update interval, discovery, reconnect interval. New options (HOMEd) start off, Home Assistant prefix `homeassistant`. |
| VPN (WireGuard) | Local and endpoint settings, keys, allowed IP, default route, pre-shared key. Keepalive defaults to 25. |
| Hardware | Board name, Ethernet pins / PHY / clock, UART pins, baud rate, TCP port, UART role set to Z-Stack, LED and button pins, temperature offset |

A known board name is applied. Generic `Multi_<n>` boards are matched by pins: one match is applied, several are offered as a pick list on **Hardware** (confirm it), none means choose manually.

## What is NOT imported

- **Hostname / Device ID** — now derived from the MAC (e.g. `XZG-1A2B`), so `<device-id>.local` changes. A configured MQTT topic is kept.
- Automatic-update settings of the old firmware, Zigbee role / firmware fields, Wi-Fi power / mode and IPv6, log refresh, and all Home Network (`hn*`) settings.
- Files in the old file system other than the hardware config.
- Old backup files (still not accepted by *Restore*).
- Temperature readings may differ slightly after migration (sensor noise).

The import runs once. If you cancel in the countdown, nothing is written and the next run imports again.

## After the migration

- **IP:** same as before; a DHCP reservation tied to the old hostname may not match. Or use `http://<device-id>.local/`.
- **Re-check:** **Hardware** (board, especially after a pick list), **Network**, **General** (Device ID, time zone), **UARTs** (role, baud), **MQTT**, **VPN**, web login. See [Hardware & LEDs](hardware.md), [Network](network.md), [Serial & Zigbee](serial-zigbee.md), [MQTT & Home Assistant](mqtt.md), [VPN](VPN.md).
- A device that was in USB work mode keeps the TCP socket closed until you set the UART *Port* back to `Network`.
- Home Assistant: delete the old entities and let the new discovery entities appear.
- Create a new backup in **Tools** afterwards.

## If something goes wrong

| Situation | Result |
|---|---|
| Unknown table, unknown bootloader, full NVS, network or download failure before the countdown ends | Nothing is written. The old firmware starts again. |
| You press Cancel in the countdown | Old firmware boots, nothing changed. |
| Reset, crash or power cut after the countdown | Old firmware is gone; the bridge resumes by itself or shows *Try again*. |
| Power cut in the final write of bootloader and partition table (measured 0.2-0.6 s) | The device may not boot; it then needs a USB flash. See [Install](install.md). |
| Power cut while the loader installs the app | The loader repeats the install. |

USB recovery: [Install](install.md#flashing-a-device-over-usb) (`flash.json` keeps the imported settings). **The bridge cannot go back to the old firmware.**

## Old and new firmware compared

| Area | Old firmware | This firmware |
|---|---|---|
| Hostname | `xzg.local` | `<device-id>.local`, e.g. `XZG-1A2B.local`. Device ID defaults to the last two MAC bytes. |
| Hardware config | `configHw.json`, edited in a file browser | No `configHw.json`. Hardware is stored in NVS and edited on the **Hardware** page, with board autodetect and "Re-run autodetect". |
| LEDs | Power, Mode and Zigbee LED | Only Power and Mode LED. No Zigbee LED. |
| Factory reset | Hold the button at power-up | Hold the button for 2 s at power-up (erases NVS), or use the **Tools** page. |
| Button | Mode change, factory reset | At boot: hold 2 s = factory reset. While running: click = LEDs off until reboot; hold 3-5 s = network/USB mode; hold 5 s or longer = BSL. |
| Radio firmware flashing | From a URL or file in the firmware | Flashed by the gateway itself from the **UARTs** page (Repository, URL or file). |
| Update schedule | Hour / day auto-install | Check at a set time and weekday, optional auto-install ([Update](update.md#scheduled-check)). |
| Access | Default `admin` / `admin` | Login off by default; access lists available. |

### MQTT

All topics and payloads changed.

- Availability moved from `<id>/avty` to `<topic>/status`. The base topic defaults to `XZG`, not the device ID.
- `<topic>/state` has different JSON keys.
- Commands are no longer a JSON `{"cmd": ...}` message; each command has its own topic `<topic>/cmd/<name>`.
- The old `/io/*` status topics are gone.
- Home Assistant discovery: new topics and entities (see After the migration). HOMEd is supported.

Update automations and dashboards; full list: [MQTT & Home Assistant](mqtt.md).

### HTTP API

The single `/api` endpoint remains, but the old action tables are obsolete. Page and command IDs changed, several commands were removed (radio flashing, log clearing, NVRAM erase, Zigbee LED toggle), and requests now require authentication when login is on. Scripts written for the old API must be checked against [HTTP API](http_api.md).

### Zigbee2MQTT / ZHA

- Zigbee2MQTT: `tcp://<ip>:6638`; ZHA: `socket://<ip>:6638`.
- mDNS discovery: service `_xzg._tcp` on the new hostname. Old `xzg.local` / `mdns://xzg` entries must be updated.
- EZSP boards can use a different baud rate (for example 921600 on Sonoff Dongle-M).

## Not yet available

- Husarnet (dropped).
- Ethernet-to-Wi-Fi failover at runtime and the Wi-Fi TX power setting.
- Spinel / CPC / Z-Wave probes.
- mDNS serial services (`_zigstar_gw`).
- Restoring old backup files (settings come over via the bridge instead).

## New in this firmware

Local Zigbee coordinator with device pages and OTA for end devices, the loader with recovery, access control and firewall, WireGuard, netlog sinks, Bluetooth (proxy and sensor reading), infrared, IPv6, radio firmware flashing, crash dump, backup/restore and captive portal. See [Features](features.md).
