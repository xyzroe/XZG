# Quick start

## 1. Flash

Flash over USB with the [web installer](install.md) or write the `-full.bin` of your board variant at 0x0. Old Arduino-based XZG: use the [migration bridge](migration.md) over the air instead.

## 2. First boot

1. Connect Ethernet (default: enabled, DHCP). Wi-Fi client mode is off by default.
2. The device ID is `XZG-XXXX`, where XXXX are the last two bytes of the Ethernet MAC. It is used as host name and AP name.
3. Open `http://<device-id>.local/` or use the address from your router's DHCP list.

**No network?** After about 60 seconds without Ethernet or Wi-Fi the device starts a fallback access point:

| Item | Value |
|---|---|
| SSID | `XZG-XXXX` (the device ID) |
| Password | none, open network (unless you set one, 8+ characters) |
| Address | `192.168.4.1` |

Join it; the captive portal usually opens by itself, otherwise open `http://192.168.4.1/`.

No login by default — see [Security & access](security.md).

## 3. Check the board

On the **Hardware** page confirm the detected board (or pick one / enter pins) and save. See [Supported hardware](hardware.md).

## 4. Set the network

Optional: Wi-Fi, static IP, device ID — [Network](network.md), [General](general.md).

## 5. Connect Zigbee software

Set the radio role and UART in [UARTs & serial bridge](serial-zigbee.md). Defaults: UART1 on TCP port 6638, UART2 on 6639.

| Software | Setting |
|---|---|
| Zigbee2MQTT | `port: tcp://<device-ip>:6638`, adapter `zstack` (TI) or `ember` (Silabs) |
| Home Assistant ZHA | `socket://<device-ip>:6638`, radio type ZNP (TI) or EZSP (Silabs) |

For MQTT and Home Assistant discovery of the gateway itself see [MQTT](mqtt.md).

Without Zigbee2MQTT/ZHA the gateway can run the network itself: **Zigbee** page -> *Settings* (UART, radio type) -> **Permit join**. See [Zigbee coordinator](zigbee.md).

Want rules without Home Assistant? See [Automations](automations.md).

## 6. Update

- ESP32 firmware: *Tools -> Firmware update -> Check / Install* (automatic check is off by default). Local file and recovery: [Update & recovery](update.md).
- Radio firmware (CC26xx/EFR32): **UARTs** page, **Radio firmware** card — [UARTs & serial bridge](serial-zigbee.md#radio-firmware).
