# General

![General page, Device ID and Timezone fields](assets/images/wiki/general-device-id-timezone.png)

## Device card

| Setting | Description | Default |
|---|---|---|
| Device ID | Name used for mDNS (`<device-id>.local`), DHCP, the fallback AP and MQTT/Home Assistant. 3–49 Latin letters and digits, no spaces. `XXXX` = last two bytes of the Ethernet MAC. Changing it restarts the device. | `XZG-XXXX` |
| Time zone | See [Time](time.md). Applies without a restart. | Europe/Berlin |

## Interface language

| Setting | Description | Default |
|---|---|---|
| Interface language | Language of the web interface. Saved on the device, the same for every browser. The gateway downloads the translation from GitHub (through the GitHub mirror if set); English until then or if that fails. After updating to 20261230 choose it again. See [Languages](web-interface.md#languages). | English |

## Firmware update

Automatic update check — see [Update & recovery](update.md#scheduled-check).

| Setting | Description | Default |
|---|---|---|
| Automatic update check | Check GitHub periodically | Off |
| New firmware check time | Time of day (HH:MM, local time) | 01:00 |
| Day of week | Every day, Mon … Sun | Every day |
| Install updates automatically | Install an available release right after the check | Off |

## GitHub mirror

| Setting | Description | Default |
|---|---|---|
| GitHub mirror | Empty = GitHub directly. For places where GitHub is blocked (e.g. China). **Replace domain** (switch off): `kkgithub.com`, so `github.com` becomes `kkgithub.com`. **Prefix** (switch on): `gh-proxy.com`, so the address is put in front of the full GitHub URL. Used for updates, the release list, the radio firmware and the language file. | empty |

Details and the full list of what goes through the mirror: [GitHub mirror](https://github.com/xyzroe/XZG/blob/main/docs/GITHUB_MIRROR.md).

## LED configuration

Hidden if the device has no LEDs ([Supported hardware](hardware.md#led-indicators)).

![General page, LED configuration card with disable switches and night mode](assets/images/wiki/general-led-card.png)

| Setting | Description | Default |
|---|---|---|
| Full disable → Power LED / Work mode LED | LED off permanently; the identify link flashes it. | off |
| Night mode | LEDs off between start and end time (HH:MM, may cross midnight). Needs valid time ([Time](time.md)). | off |

Also via MQTT (`night`, `ledpwr`, `ledusb` — [MQTT](mqtt.md#commands)) and the button (click = LEDs off until reboot — [Supported hardware](hardware.md#button)).

## Web login

See [Security & access](security.md#web-login).

## IP access lists

See [Security & access](security.md#ip-access-lists).
