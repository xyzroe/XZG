# UARTs & serial bridge

XZG makes the serial port of a Zigbee radio available over TCP, so Zigbee2MQTT, ZHA or other software use the radio as if it were plugged in by USB. Use it if you already run such software; without a server, let the gateway run the network itself: [Zigbee coordinator](zigbee.md).

UART pins (TX, RX, RTS, CTS, RST, BSL) are set on the [Hardware page](hardware.md#hardware-page).

## How the bridge works

- Up to **2 bridges**: UART1 and UART2 (UART2 only on SoCs with more than two hardware UARTs).
- Transparent UART <-> TCP: any protocol works unchanged.
- A UART without TX or RX pin, or with its link off, is skipped.
- Listens on all interfaces, up to **5 clients per port**; extra clients are dropped.
- With the firewall on, the client IP must be allowed for the **bridge** service ([Security & access](security.md#ip-access-lists)).

## UART settings

![UARTs page, one UART card with Role, Port, baud and radio buttons](assets/images/wiki/uarts-page.png)

| Setting | Description | Default |
|---|---|---|
| TCP port | 1..65535, different for each UART | UART1 6638, UART2 6639 |
| Baud rate | 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600 | 115200 |
| Role | What is connected (see [Radio roles](#radio-roles)); set on the Hardware page | Raw |
| Port | **Network**, **USB** or **Zigbee coordinator** (see [USB mode](#usb-mode)) | Network |

The serial format is fixed at **8N1** without flow control. Each UART card shows socket state, connection time and traffic.

Over the API the baud can be changed at runtime (1200..2000000); it is stored only if it is a multiple of 9600 (for example 500000 is runtime only). In USB mode the USB side follows it.

## USB mode

The **Port** select of each UART card:

- **Network**: served over TCP.
- **USB**: the UART is connected to the board's USB port; a computer sees the radio as a USB serial device.
- **Zigbee coordinator**: the gateway drives the radio itself; no TCP port. Chosen on the [Zigbee page](zigbee.md).

Rules:

- Only one UART can be in USB mode; selecting it makes the other one Network.
- Changing it needs a restart. The UART must have pins.
- In USB mode no TCP port is opened and serial console logs are blocked; use network log sinks.
- RST/BSL stay released in USB mode (the USB chip's RTS/DTR may drive the same lines).
- Holding the board button **3–5 s** toggles UART1 between Network and USB and restarts ([Button](hardware.md#button)).

## Radio roles

Set per UART on the Hardware page; applies after Save without a restart. The local Zigbee coordinator needs a role other than Raw.

| Role | Meaning |
|---|---|
| Raw (bridge only) | Plain bridge: no reset sequences or probes, only manual pin control |
| Z-Stack (TI) | TI ZNP radios (CC26xx / CC13xx / CC2538) |
| EZSP (Silabs) | Silicon Labs NCP with EZSP |
| ZBOSS | ZBOSS NCP (for example the ESP32-H2 of the ESP-Thread-BR-S3); default baud 460800 |

Thread (Spinel), multipan (CPC), Z-Wave and BLE radios have no role of their own; use Raw. On Raw (or when the role probe gets no answer) a Spinel / CPC probe can still identify the radio firmware.

## Radio card

![UARTs page, radio card with Restart, Flash Mode and info rows](assets/images/wiki/uarts-radio-card.png)

Buttons depend on the role; on Raw, **Restart** and **Flash Mode** answer HTTP 409.

| Button | Action |
|---|---|
| Restart | Reboots the radio |
| Flash Mode | Reboots the radio into its bootloader and takes exclusive control (see [Radio firmware](#radio-firmware)) |
| Router Reconnect | Z-Stack only: pulses BSL to make a router rejoin |
| Check Zigbee connect | Ping test |
| Check Zigbee version | Reads the firmware version |
| Identify chip | Z-Stack only: reads the chip model through the bootloader; the radio restarts for about 2 s |

Info rows: chip model, firmware, protocol, IEEE address, last update. Info is read in the background after boot, not while a client or flash job uses the radio ("Busy: a client uses the radio"). For Z-Stack the firmware is the code revision (for example 20260101); the chip model is read only at boot and on **Identify chip**. After changing the role, Save before identifying.

### Manual control

**RST** and **BSL** switches drive the lines by hand (on = High, off = Low), runtime only. They are locked while a sequence or flash mode owns the lines.

### Reset and boot sequences

Lines are active low unless the board says otherwise. A button is refused if a line it needs is not configured.

| Role | Restart | Bootloader / Flash Mode |
|---|---|---|
| Z-Stack | RST low 50 ms, release 500 ms | RST low, BSL low 50 ms, RST release 500 ms, BSL release 500 ms |
| EZSP | BSL released, RST low 300 ms, release 500 ms | BSL released, RST low 300 ms, BSL low 300 ms, RST release 600 ms, BSL release 300 ms |

## Radio tools

On the **UARTs** page, for a UART with a radio role. They work in bridge mode and with the local coordinator (the coordinator pauses during the operation). They are refused while a client (Zigbee2MQTT / ZHA) is connected to the UART, the radio is being flashed, or another radio operation or scan runs: disconnect the client first. Some radios do not support them (the card says "Not supported here").

### Channel scan

Card **Channel scan**: set **Time per channel** and **Passes**, press **Start scan** (**Abort** stops it). The result shows energy on channels 11-26, the best channel and the Wi-Fi channels. Z-Stack reports relative energy, so dBm values are an estimate. A Z-Stack chip is scanned only while its network runs; with **Blank TI chip: temporary network for the scan** a chip without a network is scanned with a temporary network, which is removed afterwards (a chip that holds a network is not touched). Not available for Raw/unknown protocol or ZBOSS. To change the channel, use the Zigbee page (local coordinator) or Zigbee2MQTT / ZHA (bridge).

![Channel scan card with the result](assets/images/wiki/uarts-channel-scan.png)

### Erase network (NV)

Card **Radio tools**, **Erase network (NV)** with button **Erase…**: removes the Zigbee network stored in the radio chip; paired devices must be paired again. Download a backup first. Levels: *Full (default)* deletes every network item (up to a minute); *Quick* drops the network on the next start (keys and counters may remain). Optionally **Also clear the coordinator's device list**, and a **New IEEE address (optional)** written before the new network is formed. Restart the device afterwards.

![Radio tools card](assets/images/wiki/uarts-radio-tools.png)

### IEEE address

**IEEE address** shows the address in use and its source (*Override (NV)*, *Write-once (MFG)*, *Factory*, *CCFG secondary*). **Read**, **Read factory / CCFG** (starts the TI ROM bootloader for a moment), **Write…** and **Remove override** (back to the factory address). Write targets: *Override in NV (rewritable)*; *Write-once MFG token* is **permanent**; *TI CCFG secondary* is risky (a power loss can brick the chip). Enter 16 hex digits. A chip that holds a network refuses the change: use **Erase…** with a new address. Paired devices may not rejoin after the address changes.

## Radio firmware

![Radio firmware card with Repository, URL and File sources](assets/images/wiki/uarts-radio-fw-card.png)

The gateway flashes the Zigbee chip itself, without a PC or external flasher (the ESP32 firmware is updated separately: [Update & recovery](update.md)). Each UART with a radio role has a **Radio firmware** card with three sources:

- **Repository**: the [XZG-MT firmware list](https://github.com/xyzroe/XZG-MT/tree/fw_files) for the detected chip.
- **URL**: an `https://` link to a `.hex`, `.gbl` or `.bin` file.
- **File**: a file from the computer.

The file is checked (chip, flash size, EFR32 flash base, TI bootloader pin) in the browser and again on the gateway before anything is erased. **Flash anyway** accepts an unknown chip or board, but never an image for another chip family or flash size, or a TI image that would disable the bootloader. Afterwards the radio is read again; role and baud follow the new firmware.

During a job the TCP bridge takes no clients, MQTT is paused, and a local coordinator is paused and resumed afterwards (this needs a coordinator image; router / Thread images need the UART in Network mode). If writing fails after the bootloader was entered, the radio stays in the bootloader and can be flashed again.

**Flash Mode** (radio card) does the same lock (no new clients, MQTT paused). It ends after **5 minutes** without network-to-UART traffic, or on Restart / Router Reconnect. GitHub updates are refused while it is on.

## Connecting clients

!!! note
    These strings are not taken from the firmware; check the docs of your Zigbee2MQTT / ZHA version.

| Client | Setting |
|---|---|
| Zigbee2MQTT | `serial: port: tcp://<device-ip>:6638`, adapter `zstack` (TI) or `ember` (Silabs). A baud rate is normally not needed over TCP (UNVERIFIED for your Z2M version). |
| Home Assistant ZHA | Port `socket://<device-ip>:6638`, radio type ZNP (TI) or EZSP (Silabs). |
| Other software | Any client that opens a TCP serial port (`tcp://` or `socket://`). UART2: port 6639. |

If the radio does not answer, set the UART baud to what the radio firmware expects (115200 for most TI Z-Stack builds).

## Supported radios

- **TI** CC26xx / CC13xx / CC2538 / CC26x4 with Z-Stack: ping, version, identify, flashing. Recognised: CC2652P7, CC1352P7, CC2652P2, CC2652RB, CC2538, CC2674P10. Verified on CC2652P7; other TI chips UNVERIFIED on hardware.
- **Silicon Labs** EFR32MG with EZSP: identify, reset and bootloader sequences. Verified with the Sonoff Dongle-M.
- **ZBOSS** NCP (for example ESP32-H2): chip model read once at boot.
- Any other serial radio: **Raw** bridge only.

## Troubleshooting

| Problem | Check |
|---|---|
| Client cannot connect | UART has TX/RX pins and its link is on; port 6638 / 6639; not in USB or coordinator mode; access list allows the client for **bridge** |
| Connection refused after a few clients | Maximum 5 clients per port |
| Client is refused | Flash mode is on, or a probe or radio firmware job owns the radio |
| MQTT stops publishing | Flash mode is on; it ends after 5 minutes without traffic or on Restart |
| Info shows "Busy: a client uses the radio" | Disconnect the client and refresh |
| Restart / Flash Mode gives 409 | Role is Raw, or RST/BSL are busy or not configured |
| Radio firmware job refused (409) | Another job runs, or the UART is busy (client, flash mode) |
| Wrong or no chip info | Save the role first; use **Identify chip** (Z-Stack) |
| No serial logs in USB mode | Expected; use network log sinks |
