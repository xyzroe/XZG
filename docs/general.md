# General

The **General** page (`/general`) holds the identity of the device and its behaviour: name, time zone, LEDs, update schedule, web login and IP access lists.

![General page, Device ID and Timezone fields](assets/images/wiki/general-device-id-timezone.png)

## Device card

| Setting | Description | Default |
|---|---|---|
| Device ID | The one name the device uses everywhere: mDNS hostname (`<device-id>.local`), DHCP hostname, the fallback access point name and the MQTT/Home Assistant identifiers. 3 to 50 characters, Latin letters and numbers, no spaces. If it is empty on first boot, `XZG-XXXX` is used (the last two bytes of the Ethernet MAC). Changing it restarts the device. | `XZG-XXXX` |
| Time zone | See [Time](time.md). Changing it applies immediately without a restart. | Europe/Berlin |
| XZG-MT bridge API | Serves the XZG-MT emulation endpoints on port 8765 (see [XZG-MT bridge](mt-bridge.md)). Default **on**; saving a change restarts the device. | on |

## Firmware update

Schedule of the automatic update check — see [Update & recovery](update.md#scheduled-check) for what it does:

| Setting | Description | Default |
|---|---|---|
| Automatic update check | Check GitHub periodically | Off |
| New firmware check time | Time of day (HH:MM, local time) | 01:00 |
| Day of week | Every day, Mon … Sun | Every day |
| Install updates automatically | Install an available release right after the check | Off |

## LED configuration

Hidden if the device has no LEDs ([Supported hardware](hardware.md#led-indicators)).

![General page, LED configuration card with disable switches and night mode](assets/images/wiki/general-led-card.png)

| Setting | Description | Default |
|---|---|---|
| Full disable → Power LED / Work mode LED | Switches the selected LED off permanently. Each has an identify link that flashes the LED. | off |
| Night mode | Switches the LEDs off between a start and end time (HH:MM; the window may cross midnight). Requires valid time (NTP — see [Time](time.md)). | off |

The same toggles exist over MQTT (`night`, `ledpwr`, `ledusb` commands — see [MQTT](mqtt.md#commands)) and through the button (click = LEDs off until reboot — see [Supported hardware](hardware.md#button)).

## Web login

Username and password for the web interface — see [Security & access](security.md#web-login).

## IP access lists

Whitelist/blacklist firewall — see [Security & access](security.md#ip-access-lists).
