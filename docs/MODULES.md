# Modules

**Settings → General → Modules** turns the optional parts of the gateway on and off. The side menu shows a module only while it is on. Opening the page of a module that is off (for example a bookmarked `/ble`) shows a notice with a link to this card.

| Module | Control | Takes effect | Menu entry shown when |
|---|---|---|---|
| Bluetooth (BLE) | mode *Off* / *Proxy* / *Read sensors* (`bleRole`; *Read sensors* only in builds with `CONFIG_XZG_BLE_PARSE`) | after the reboot that follows saving | `bleRole` > 0 |
| Zigbee coordinator (remote radio over TCP) | switch + `tcp://host:port` + radio type (`zbUrl`, `zbAdapter`) | the coordinator restarts | the coordinator has a line (`zbOn`): a UART in local mode or TCP |
| Automations | engine switch (`on` of `automationCfg`, off by default) | at once, no reboot | the switch is on (`auEnbl`) |
| IR | no switch: on when an IR pin is assigned on the Hardware page | — | `irHw` |

A row is missing when the build has no such module (`-minimal` has no Zigbee; `auEnbl` is absent without automations).

## Zigbee coordinator

The XZG coordinator stack can drive a radio on its own UART or a **remote radio over TCP** (for example another gateway in bridge mode). The UART line is chosen on the **UARTs** page (mode *Local coordinator*); while it is set, the TCP switch in Modules is locked and says which UART is used. The Zigbee page keeps only the operating settings (baud rate, channel, device limit, TX power, network).

## HTTP

Modules uses the existing endpoints, nothing new is stored:

- `GET /api?action=1&param=root` (root status): `bleRole`, `zbOn`, `zbLine`, `irHw`, `auEnbl`.
- `POST /saveParams` with `pageId=12&bleRole=<0|1|2>` (BLE, reboots).
- `POST /saveParams` with `pageId=13&zbPort=3&zbUrl=tcp://...&zbAdapter=<n>` to switch the TCP coordinator on, `pageId=13&zbPort=0` to switch it off.
- `POST /api/automation/cfg` `{"on":true|false}` with the header `X-XZG: 1`.

Old settings and backups keep working: the stored keys did not change.
