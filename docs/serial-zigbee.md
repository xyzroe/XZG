# UARTs & serial bridge

XZG's original job: turn the serial port of a Zigbee radio into a **network service**. Zigbee2MQTT, ZHA and any other software talk to the radio through a TCP socket — as if it were plugged in by USB. Everything is configured on the **UARTs** page of the web UI.

**When to use it:** you already run Zigbee2MQTT, ZHA or other Zigbee software and just want the coordinator on the network. If you have no server at all, let the gateway run the network itself instead: [Zigbee coordinator](zigbee.md).

The UART pins themselves (TX, RX, RTS, CTS, RST, BSL) are set on the **Hardware** page — see [Supported hardware](hardware.md#hardware-page).

## How the bridge works

- The firmware supports up to **2 bridges**: UART1 and UART2 (UART2 only on SoCs that have more than two hardware UARTs).
- Each bridge is a **transparent UART <-> TCP server**. The firmware does not parse the traffic, so any protocol works unchanged (Zigbee2MQTT, ZHA and others).
- A UART is skipped if its TX or RX pin is not set, or its link is off.
- The server listens on all interfaces, with up to **5 clients per port**. An extra client is dropped.
- If the firewall is enabled, the client IP must be allowed for the **bridge** service (see [Security & access](security.md#ip-access-lists)).

## UART settings

![UARTs page, one UART card with Role, Port, baud and radio buttons](assets/images/wiki/uarts-page.png)

| Setting | Description | Default |
|---|---|---|
| TCP port | One port per UART, 1..65535. The two ports must differ ("UART TCP ports must differ"). | UART1 6638, UART2 6639 |
| Baud rate | 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600 | 115200 |
| Role | What the firmware expects on this UART (see below); set on the **Hardware** page together with the RST/BSL levels | Raw |
| Port | **Network**, **USB** or **Zigbee coordinator** (see below) | Network |

The serial format is fixed at **8N1** (8 data bits, no parity, 1 stop bit) with no flow control. The firmware can apply other formats (7 data bits, odd/even parity, 2 stop bits, RTS/CTS), but the Web UI and API do not expose those settings.

The **UARTs** page has one Save button for ports, baud and USB mode. Each UART has a status card with **Socket** (client state), **Connection time** and **Traffic** (tx / rx in KB).

A baud rate can also be changed at runtime through the API (1200..2000000). It is stored only if it is a multiple of 9600; other values (for example 500000 for some TI firmware) are runtime only. In USB mode the USB side follows the new baud.

## USB mode

On each UART card the select **Port** has the options **Network**, **USB** and, when the local coordinator is set to this UART, **Zigbee coordinator**.

- **Network**: the UART is served over TCP.
- **USB**: that UART is connected to the board's USB port, so a computer sees the radio as a USB serial device.
- **Zigbee coordinator**: the firmware itself drives the radio as the coordinator of its own network; no TCP port is opened. It is chosen on the Zigbee page, see [Zigbee coordinator](zigbee.md).
- Only one UART can be in USB mode. Selecting USB on one UART makes the other one Network.
- Changing it needs a restart. The error "USB bridge: that UART is not configured" appears if the UART has no pins.
- In USB mode **no TCP port is opened** for that UART, and serial console logs are blocked. Use the network log sinks instead.
- The RST/BSL pins are left released in USB mode, because the USB chip's RTS/DTR lines may drive the same nets.
- Holding the board button for **3–5 s** toggles between network and USB mode (UART1), saves the setting and restarts the device (all button actions: [Supported hardware](hardware.md#button)).

## Radio roles

The **Role** tells the firmware what is connected. It is set per UART on the Hardware page and applies after Save, without a restart. The local Zigbee coordinator needs a role other than Raw.

| Role | Meaning |
|---|---|
| Raw (bridge only) | Plain bridge. No reset sequences, no probes; only manual pin control. |
| Z-Stack (TI) | TI ZNP radios (CC26xx / CC13xx / CC2538). |
| EZSP (Silabs) | Silicon Labs NCP with EZSP. |
| ZBOSS | ZBOSS NCP (for example the ESP32-H2 of the ESP-Thread-BR-S3). The default baud is 460800. |

!!! note
    "Coordinator" and "router" are not roles. Thread/Spinel, CPC, Z-Wave and BLE probes are not in the firmware. The bridge still passes any protocol in Raw mode.

## Radio card

![UARTs page, radio card with Restart, Flash Mode and info rows](assets/images/wiki/uarts-radio-card.png)

Buttons depend on the role. On Raw, **Restart** and **Flash Mode** answer HTTP 409.

| Button | Action |
|---|---|
| Restart | Reboots the radio |
| Flash Mode | Reboots the radio into its bootloader and takes exclusive control |
| Router Reconnect | Z-Stack only: pulses the BSL pin to make a router rejoin |
| Check Zigbee connect | Ping test |
| Check Zigbee version | Reads the firmware version |
| Identify chip | Z-Stack only. Reads the chip model through the bootloader; the radio restarts for about 2 seconds (the UI asks for confirmation) |

Info rows: **Chip model**, **Firmware**, **Protocol**, **IEEE address**, **Updated** ("at boot" / "N s ago"). Possible states: "Not detected", "unknown", "Busy: a client uses the radio", "Save first: the device still uses the stored role", "Save to identify".

Radio info is read in the background after boot, and not while a client, flash mode or a WebSocket session uses the radio. For Z-Stack the firmware is the code revision (for example 20260101); the chip model is read only at boot and on **Identify chip**.

### Manual control

The section **Manual control** has an **RST** and a **BSL** switch ("Drive this line by hand (on = High, off = Low); runtime only"). The state shows "active (asserted)" or "idle (released)". While a sequence or flash mode owns the lines, the UI shows "Lines busy: a sequence or flash mode owns them".

### Reset and boot sequences

Lines are active low unless the board says otherwise. A button is refused if a line it needs is not configured.

| Role | Restart | Bootloader / Flash Mode |
|---|---|---|
| Z-Stack | RST low 50 ms, release 500 ms | RST low, BSL low 50 ms, RST release 500 ms, BSL release 500 ms |
| EZSP | BSL released, RST low 300 ms, release 500 ms | BSL released, RST low 300 ms, BSL low 300 ms, RST release 600 ms, BSL release 300 ms |

## Flash mode

**Flash Mode** is used with a flasher such as [XZG-MT](https://mt.xyzroe.cc) to write the radio's own firmware (the Zigbee chip). While the gateway firmware updates only the ESP32 ([Update & recovery](update.md)), the radio firmware is flashed from the browser:

1. Press **Flash Mode** on the radio card — the radio reboots into its bootloader and the gateway takes exclusive control.
2. Open the **MT** page ([XZG-MT bridge](mt-bridge.md)) or [mt.xyzroe.cc](https://mt.xyzroe.cc), choose "Local Serial via Bridge", pick the UART and flash.

While flash mode is on:

- No additional TCP client is accepted while one is connected, and MQTT publishing is paused.
- It switches off by itself after **5 minutes** without network-to-UART traffic, and on Restart or Router Reconnect.
- The log shows "flash mode on/off". GitHub updates are refused while it is on.

## WebSocket bridge and XZG-MT

The device also offers a WebSocket endpoint `/connect?host=..&port=<6638|6639>` (binary frames <-> UART; port 6639 selects UART2). Only one session at a time; if a TCP client or another WebSocket is active the answer is HTTP 503 "radio busy".

The path `/mt/` reverse-proxies the XZG-MT flasher UI from `mt.xyzroe.cc` over plain HTTP; nothing is stored on the device, and the device needs internet access for it. XZG-MT can use "Local Serial via Bridge" with `/dev/uart1` (port 6638) and `/dev/uart2` (port 6639). The dedicated page is [XZG-MT bridge](mt-bridge.md).

## Connecting clients

!!! note
    The firmware contains no client connection strings. The strings below are **general knowledge** about how these programs usually work. Check the documentation of your Zigbee2MQTT / ZHA version.

| Client | Setting |
|---|---|
| Zigbee2MQTT | `serial: port: tcp://<device-ip>:6638`, adapter `zstack` (TI) or `ember` (Silabs). A baud rate is normally not needed over TCP (UNVERIFIED for your Z2M version). |
| Home Assistant ZHA | Port `socket://<device-ip>:6638`, radio type ZNP (TI) or EZSP (Silabs). |
| Other software | Any client that can open a TCP serial port (`tcp://` or `socket://`). For UART2 use port 6639. |

If the radio does not answer, check the baud rate: set the baud on the UART card to what the radio firmware expects (for example 115200 for most TI Z-Stack builds).

## Supported radios

- **TI** CC26xx / CC13xx / CC2538 / CC26x4 with Z-Stack: ping, version, identify, flashing through the bootloader (via XZG-MT). Recognised models include CC2652P7, CC1352P7, CC2652P2, CC2652RB, CC2538, CC2674P10. Verified on CC2652P7 boards; other TI chips are UNVERIFIED on hardware.
- **Silicon Labs** EFR32MG with EZSP: identify, reset and bootloader sequences. Verified on hardware with the Sonoff Dongle-M (shown as "EFR32MG<n>").
- **ZBOSS** NCP (Espressif, for example ESP32-H2): the chip model is read once at boot from the Espressif ROM.
- Any other serial radio: **Raw** bridge only.

## Troubleshooting

| Problem | Check |
|---|---|
| Client cannot connect | UART has TX/RX pins and role/link is on; right port (6638 / 6639); not in USB mode; IP access list allows the client for **bridge** |
| Connection refused after a few clients | Maximum 5 clients per port |
| Second client is refused | Flash mode is on, or a probe/WebSocket owns the radio |
| MQTT stops publishing | Flash mode is on (paused); it ends after 5 minutes of no traffic or on Restart |
| Info shows "Busy: a client uses the radio" | Disconnect the client and refresh |
| Restart / Flash Mode gives 409 | Role is Raw, or the RST/BSL lines are busy or not configured |
| Wrong or no chip info | Save the role first; use **Identify chip** (Z-Stack) |
| No serial logs in USB mode | Expected; use network log sinks |
| `/connect` returns 503 | Another client or WebSocket is using the radio |
