# Supported hardware

XZG runs on **ESP32 and ESP32-S3 boards** with a serial Zigbee radio (TI, Silicon Labs, Espressif and others). Ethernet is optional — boards without it work over Wi-Fi. Two things make almost any board work:

1. **Ready-made board presets.** The firmware ships with **21 board profiles** — from Zig-Star, SMLIGHT, TubesZB, cod.m, HamGeek, SmartAll, Sonoff and more. A board is **detected automatically on first start**, and you can pick another one by hand at any time.
2. **Fully configurable pins.** Every pin — the Ethernet PHY and its pins, UART RX/TX/RTS/CTS/RST/BSL, the button, the LEDs, the UART select — is set on the **Hardware** page of the web interface. Boards that are not in the list can be described by hand.

!!! question "Check your device"
    Not all devices with this firmware have LEDs and a button. These features are only available on devices that have them physically present.  
    If your device does not have them, the corresponding options are hidden in the web interface.

## Board presets

The presets come from the firmware's board list (`websrc/boards/boards.json`); the pin assignments live there too.

| Board preset | Vendor | Chip | Ethernet | Radio |
|---|---|---|---|---|
| SLS-classic | – | ESP32 | none | Z-Stack (ZNP) |
| UZG-01 | Zig-Star | ESP32 | LAN8720 | Z-Stack (ZNP) |
| SLZB-06 | SMLIGHT | ESP32 | LAN8720 | Z-Stack (ZNP) |
| ZigStar LAN | Zig-Star | ESP32 | LAN8720 | Z-Stack (ZNP) |
| LilyZig | Zig-Star | ESP32 | LAN8720 | Z-Stack (ZNP) |
| Olizig | Zig-Star | ESP32 | LAN8720 | Z-Stack (ZNP) |
| China-GW | – | ESP32 | LAN8720 | Z-Stack (ZNP) |
| TubesZB-eth | TubesZB | ESP32 | LAN8720 | Z-Stack (ZNP) |
| TubesZB-eth_usb | TubesZB | ESP32 | LAN8720 | Z-Stack (ZNP) |
| TubesZB-poe | TubesZB | ESP32 | LAN8720 | Z-Stack (ZNP) |
| TubesZB-poe-2022 | TubesZB | ESP32 | LAN8720 | Z-Stack (ZNP) |
| TubesZB-poe-2023 | TubesZB | ESP32 | LAN8720 | Z-Stack (ZNP) |
| CZC-1.0 | cod.m | ESP32 | LAN8720 | Z-Stack (ZNP) |
| HG POE Plus | HamGeek | ESP32 | LAN8720 | Z-Stack (ZNP) |
| WGNETZG | – | ESP32 | LAN8720 | Z-Stack (ZNP) |
| SmartAll ZgwMix | SmartAll | ESP32 | LAN8720 | Z-Stack (ZNP) |
| ZG-806Z | – | ESP32 | none | Z-Stack (ZNP) |
| ZB-GW03-V1.2 | – | ESP32 | LAN8720 | EZSP |
| Sonoff Dongle-M | – | ESP32 | IP101 | EZSP (921600 baud) |
| T-ETH-Lite-ESP32 | LilyGO | ESP32 | RTL8201 | – (no radio in the preset; set it manually) |
| ESP-Thread-BR-S3 | Espressif | ESP32-S3 | W5500 (SPI) | ZBOSS (ESP32-H2, 460800 baud) |

The radio protocol indicates the family: Z-Stack = Texas Instruments (CC26xx/CC13xx/CC2538), EZSP = Silicon Labs (EFR32), ZBOSS = Espressif (ESP32-H2). 17 presets carry a Z-Stack radio, 2 an EZSP radio, and the ESP32-S3 based ESP-Thread-BR-S3 uses ZBOSS. The [Supported devices](features.md) page lists which boards have a button, LEDs and Ethernet.

!!! tip "Custom device support"
    Any other ESP32 board can be described on the **Hardware** page of the web interface (Ethernet PHY, button, LEDs, UART pins) — see [Hardware page](#hardware-page) below.

    Please share your configuration with our community after testing. The most popular devices will be added. 🚀

## Board autodetect

On first start the firmware detects the board automatically:

1. It probes the Ethernet PHY variants of all known boards and checks the button pin.
2. It then probes the Zigbee radio (Z-Stack or EZSP) on the UART pins of each candidate.
3. One match applies the board. Several matches apply the first one and the Hardware page asks you to confirm. No match leaves the board as "Unknown" for manual setup.

The detected radio protocol, baud rate and bootloader polarity are written to the UART 1 settings. On the Hardware page a banner shows: *Several boards match this hardware. The first one is applied — check the list and confirm or choose another.* or *The board was not recognised. Select it from the list or set the pins manually and save.*, followed by *Matching boards: …*

Use **Re-run autodetect** (Board card) to run the detection again at any time.

## Hardware page

Every hardware setting — pins and board — is edited on the **Hardware** page (`/hardware`) of the web interface and stored on the device. A `configHw.json` file or file browser is not available in this firmware.

![Hardware page, all cards visible](assets/images/wiki/hardware-page.png)

| Card | Contents |
|---|---|
| Board | Board from list (+ Apply), Name, Vendor, Logo (file or URL), Custom CSS (file or URL), **Re-run autodetect** |
| Ethernet | PHY (None, LAN8720, IP101, RTL8201, DP83848, KSZ80XX, TLK110, GENERIC, W5500), PHY Addr (-1…31), CLK, MDC, MDIO, PWR / RST. W5500 shows SPI pins instead of the EMAC pins; ESP32-S3 has no EMAC, so only W5500 is offered there |
| Buttons, LEDs, sensors | Button, Power LED, Mode LED, UART select, IR transmitter, IR receiver (each with Active level HIGH/LOW), 1-Wire (DS18B20) GPIO, Temp offset (-127…127, default 0) |
| UART pins | UART 1 and UART 2: RX, TX, RTS, CTS, RST, BSL, plus the radio **Role** (Raw, Z-Stack, EZSP, ZBOSS) and the active level of RST and BSL |

![Hardware page, Ethernet PHY card](assets/images/wiki/hardware-ethernet-card.png)

GPIO lists exclude flash/PSRAM pins; input-only pins are marked. As you change a pin, the page checks it against the firmware's pin table and shows any problem (a pin already used by another function, an input-only pin chosen for an output); pins that cannot be chosen are greyed out in the list — the pin is flagged, a red line lists all problems, and **Save** is disabled while a new pin is invalid.

!!! note
    The Ethernet PHY type, its pins, the PHY address and the RMII clock mode come from the board configuration; the **Network** page only handles addressing ([Network](network.md)). The ESP32 Ethernet is the internal MAC (RMII); SPI Ethernet chips other than W5500 are not supported.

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

On the **General** page, the card **LED configuration** (hidden if the device has no LEDs) offers full disable and night mode — see [General](general.md#led-configuration).

## Button

The button is polled and acts when released:

| Press | Action |
|---|---|
| Click (50 ms to under 3 s) | Toggles the LEDs off/on until the next reboot. |
| Hold 3–5 s | Toggles work mode between network and USB. The setting is saved and the device restarts. The Mode LED flashes at 1 Hz as a cue. |
| Hold 5 s or longer | Puts the Zigbee chip into its bootloader (BSL) while the button is still held. The Mode LED flashes at 3 Hz. |
| Held down at power-up for 2 s | Factory reset: erases all stored settings and restarts the device. |

In USB mode the UART select pin (if the board has one) routes the serial lines to the USB bridge chip instead of the ESP.

## 1-Wire temperature sensor (DS18B20)

Set the **1-Wire (DS18B20)** GPIO on the Hardware page. One sensor (the first found) is read every 10 s with an internal pull-up. The dashboard shows it as **1-Wire temp** (`<t> °C`, one decimal) only when a sensor is present. **Temp offset** applies to the chip temperature only, not to the DS18B20.

## Chip information

The dashboard shows Device ID, Board, chip (model, cores × MHz), Flash, PSRAM (if present), chip temperature (if the chip has a sensor, offset applied), 1-Wire temp, uptime and versions.

## Factory reset

Two ways to erase all stored settings and restart the device:

- hold the button down while the device powers up and keep it down for about **2 s** (see [Button](#button));
- use the factory reset action on the **Tools** page ([Tools](tools.md)).

Factory reset does **not** touch the web files or the Zigbee data in `persist` (paired devices, groups). The Zigbee network parameters are in NVS and are erased.
