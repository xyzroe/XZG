# Supported hardware

XZG runs on **ESP32 and ESP32-S3 boards** with a serial Zigbee radio (TI, Silicon Labs, Espressif and others). Ethernet is optional; boards without it use Wi-Fi.

- **21 board presets**, detected automatically on first start; another can be chosen at any time.
- **All pins configurable** on the [Hardware page](#hardware-page), so unlisted boards can be described by hand.

LED and button options are hidden on devices that do not have them.

## Board presets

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

Z-Stack = Texas Instruments (CC26xx/CC13xx/CC2538), EZSP = Silicon Labs (EFR32), ZBOSS = Espressif (ESP32-H2). [Supported devices](features.md) lists which boards have a button, LEDs and Ethernet.

!!! tip "Other boards"
    Describe any other ESP32 board on the [Hardware page](#hardware-page). Please share a tested configuration with the community; popular boards get a preset.

## Board autodetect

On first start the firmware probes the Ethernet PHY and button pin of all known boards, then the Zigbee radio (Z-Stack or EZSP) on each candidate's UART pins.

- One match: the board is applied.
- Several: the first is applied and the Hardware page asks you to confirm or choose another.
- None: the board stays "Unknown"; choose it or set the pins by hand.

The detected radio protocol, baud and bootloader polarity go to the UART 1 settings. **Re-run autodetect** (Board card) repeats it.

## Hardware page

All pins and the board are set on the **Hardware** page (`/hardware`).

![Hardware page, all cards visible](assets/images/wiki/hardware-page.png)

| Card | Contents |
|---|---|
| Board | Board from list (+ Apply), Name, Vendor, Logo (file or URL), Custom CSS (file or URL), **Re-run autodetect** |
| Ethernet | PHY (None, LAN8720, IP101, RTL8201, DP83848, KSZ80XX, TLK110, GENERIC, W5500), PHY Addr (-1…31), CLK, MDC, MDIO, PWR / RST. W5500 shows SPI pins instead of the EMAC pins; ESP32-S3 has no EMAC, so only W5500 is offered there |
| Buttons, LEDs, sensors | Button, Power LED, Mode LED, UART select, IR transmitter, IR receiver (each with Active level HIGH/LOW), 1-Wire (DS18B20) GPIO, Temp offset (-127…127, default 0) |
| UART pins | UART 1 and UART 2: RX, TX, RTS, CTS, RST, BSL, plus the radio **Role** (Raw, Z-Stack, EZSP, ZBOSS) and the active level of RST and BSL |

![Hardware page, Ethernet PHY card](assets/images/wiki/hardware-ethernet-card.png)

GPIO lists exclude flash/PSRAM pins and mark input-only pins. Conflicts (a pin used twice, an input-only pin as output) are flagged, and **Save** is disabled while a new pin is invalid.

!!! note
    Ethernet PHY, pins, address and RMII clock are set here; the [Network](network.md) page only handles addressing. SPI Ethernet chips other than W5500 are not supported.

## LED indicators

There are two LEDs (no Zigbee LED):

| LED | State | Meaning |
|---|---|---|
| Power | Blinks once per second | No TCP client connected |
| Power | On | At least one client connected |
| Mode | On | USB mode |
| Mode | Off | Network mode |

Disable and night mode: [General](general.md#led-configuration).

## Button

The button acts when released:

| Press | Action |
|---|---|
| Click (50 ms to under 3 s) | Toggles the LEDs off/on until the next reboot. |
| Hold 3–5 s | Toggles network / USB mode, saves and restarts. Mode LED flashes at 1 Hz meanwhile. |
| Hold 5 s or longer | Puts the Zigbee chip into its bootloader (BSL). Mode LED flashes at 3 Hz. |
| Held down at power-up for 2 s | Factory reset: erases all stored settings and restarts the device. |

In USB mode the UART select pin (if present) routes the serial lines to the USB chip.

## 1-Wire temperature sensor (DS18B20)

Set the **1-Wire (DS18B20)** GPIO on the Hardware page. The first sensor found is read every 10 s (internal pull-up) and shown on the dashboard as **1-Wire temp**. **Temp offset** applies only to the chip temperature.

## Factory reset

Erases all settings and restarts: hold the button at power-up for about **2 s**, or use the [Tools](tools.md) page.

Web files and Zigbee data in `persist` (devices, groups) are kept; the Zigbee network parameters (NVS) are erased.
