# Hardware & LEDs

!!! question "Check your device"
    Not all devices with this firmware have LEDs and a button. These features are only available on devices that have them physically present.  
    If your device does not have them, the corresponding options are hidden in the web interface.

## LED indicators

The firmware drives two LEDs: **Power** and **Mode**.

!!! note
    Older documentation mentions a third (Zigbee) LED. It is not available in this firmware.

### Power LED

- **Blinks at 1 Hz (1)**: no TCP client is connected.
    { .annotate }

    1. :light_bulb: 1 Hz means the LED blinks once per second.

- **Constantly on**: at least one client is connected to the socket.

### Mode LED

- **On**: USB mode is active.
- **Off**: network mode is active.

### LED control in the web interface

On the **General** page, the card **LED configuration** (hidden if the device has no LEDs) offers:

| Setting | Description |
|---|---|
| Full disable → Power LED / Work mode LED | Switches the selected LED off permanently. Each has an identify link that flashes the LED. |
| Night mode | Switches the LEDs off between a start and end time (HH:MM; the window may cross midnight). Requires valid time (NTP). |

## Button

The button is polled and acts when released:

| Press | Action |
|---|---|
| Click (50 ms to under 3 s) | Toggles the LEDs off/on until the next reboot. |
| Hold 3–5 s | Toggles work mode between network and USB. The setting is saved and the device restarts. The Mode LED flashes at 1 Hz as a cue. |
| Hold 5 s or longer | Puts the Zigbee chip into its bootloader (BSL) while the button is still held. The Mode LED flashes at 3 Hz. |
| Held down at power-up for 2 s | Factory reset: erases all stored settings and restarts the device. |

In USB mode the UART select pin (if the board has one) routes the serial lines to the USB bridge chip instead of the ESP.

## Board autodetect



On first start the firmware detects the board automatically:

1. It probes the Ethernet PHY variants of all known boards and checks the button pin.
2. It then probes the Zigbee radio (Z-Stack or EZSP) on the UART pins of each candidate.
3. One match applies the board. Several matches apply the first one and the Hardware page asks you to confirm. No match leaves the board as "Unknown" for manual setup.

The detected radio protocol, baud rate and bootloader polarity are written to the UART 1 settings. On the Hardware page a banner shows: *Several boards match this hardware. The first one is applied — check the list and confirm or choose another.* or *The board was not recognised. Select it from the list or set the pins manually and save.*, followed by *Matching boards: …*

## Hardware page

| Card | Contents |
|---|---|
| Board | Board from list (+ Apply), Name, Vendor, Logo (file or URL), Custom CSS (file or URL), **Re-run autodetect** |
| Ethernet (inner heading "Ethernet"; PHY and the pins are dropdown lists, PHY Addr is a number field). W5500 shows SPI pins instead of the EMAC pins; ESP32-S3 has no EMAC, so only W5500 is offered there | PHY (None, LAN8720, IP101, RTL8201, DP83848, KSZ80XX, TLK110, GENERIC, W5500), PHY Addr (-1…31), CLK, MDC, MDIO, PWR / RST; for W5500: SPI host, SCLK, MOSI, MISO, CS, INT, clock |
| Buttons, LEDs, sensors | Button, Power LED, Mode LED, UART select (each with Active level HIGH/LOW), 1-Wire (DS18B20) GPIO, Temp offset (-127…127, default 0) |
| UART pins | UART 1 and UART 2: RX, TX, RTS, CTS, RST, BSL, plus the radio **Role** (Raw, Z-Stack, EZSP, ZBOSS) and the active level of RST and BSL |

![Hardware page, all cards visible](assets/images/wiki/hardware-page.png){ data-title="Hardware page, all cards visible" }

GPIO lists exclude flash/PSRAM pins; input-only pins are marked.

![Hardware page, Ethernet PHY card](assets/images/wiki/hardware-ethernet-card.png){ data-title="Hardware page, Ethernet PHY card" }

!!! note
    Hardware settings are stored on the device and edited here. A `configHw.json` file or file browser is not available in this firmware.

## 1-Wire temperature sensor (DS18B20)

Set the **1-Wire (DS18B20)** GPIO on the Hardware page. One sensor (the first found) is read every 10 s with an internal pull-up. The dashboard shows it as **1-Wire temp** (`<t> °C`, one decimal) only when a sensor is present. **Temp offset** applies to the chip temperature only, not to the DS18B20.

## Chip information

The dashboard shows Device ID, Board, chip (model, cores × MHz), Flash, PSRAM (if present), chip temperature (if the chip has a sensor, offset applied), 1-Wire temp, uptime and versions.

## Factory reset

Two ways to erase all stored settings and restart the device:

- hold the button down while the device powers up and keep it down for about **2 s** (see [Button](#button));
- use the factory reset action on the **Tools** page.

## Supported boards

Generated from the firmware's board list (21 boards). "–" means the board has no such pin in the list.

| Board | Vendor | Ethernet PHY | Radio protocol | Button | Power LED | Mode LED | UART select |
|---|---|---|---|---|---|---|---|
| SLS-classic | – | none | Z-Stack (ZNP) | yes | – | – | – |
| UZG-01 | Zig-Star | LAN8720 | Z-Stack (ZNP) | yes | yes | yes | yes |
| SLZB-06 | SMLIGHT | LAN8720 | Z-Stack (ZNP) | yes | yes | yes | yes |
| ZigStar LAN | Zig-Star | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| LilyZig | Zig-Star | LAN8720 | Z-Stack (ZNP) | yes | – | – | – |
| Olizig | Zig-Star | LAN8720 | Z-Stack (ZNP) | yes | – | – | – |
| China-GW | – | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| TubesZB-eth | TubesZB | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| TubesZB-eth_usb | TubesZB | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| TubesZB-poe | TubesZB | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| TubesZB-poe-2022 | TubesZB | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| TubesZB-poe-2023 | TubesZB | LAN8720 | Z-Stack (ZNP) | – | – | – | – |
| CZC-1.0 | cod.m | LAN8720 | Z-Stack (ZNP) | yes | yes | yes | yes |
| HG POE Plus | HamGeek | LAN8720 | Z-Stack (ZNP) | yes | yes | yes | yes |
| WGNETZG | – | LAN8720 | Z-Stack (ZNP) | yes | yes | yes | yes |
| SmartAll ZgwMix | SmartAll | LAN8720 | Z-Stack (ZNP) | – | yes | – | – |
| ZG-806Z | – | none | Z-Stack (ZNP) | yes | yes | yes | – |
| ZB-GW03-V1.2 | – | LAN8720 | EZSP | yes | yes | yes | – |
| Sonoff Dongle-M | – | IP101 | EZSP (921600 baud) | yes | yes | yes | – |
| T-ETH-Lite-ESP32 | LilyGO | RTL8201 | – (no radio in the list) | – | – | – | – |
| ESP-Thread-BR-S3 (ESP32-S3) | Espressif | W5500 (SPI) | ZBOSS (ESP32-H2, 460800 baud); starts the local Zigbee coordinator on UART 1 by default | yes | – | – | – |

The radio chip is not part of the list; the protocol indicates the family (Z-Stack: Texas Instruments, EZSP: Silicon Labs, ZBOSS: Espressif). Pin assignments are in the firmware sources (`websrc/boards/boards.json`).
