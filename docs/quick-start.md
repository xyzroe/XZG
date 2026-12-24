# Quick start

From a flashed device to a working Zigbee gateway.

## 1. Flash

Flash the firmware over USB; see [Install](./install.md) (write the `-full.bin` of your board variant at 0x0). A device that already runs this firmware is updated over the air instead (step 6); a device with the old Arduino-based XZG firmware can be migrated over the air with the [migration bridge](./migration.md).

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

Join it; the phone or PC normally opens the captive portal at `http://192.168.4.1/` by itself. If not, open that address manually. The captive portal works only on the standalone AP.

The web interface has no login by default.

![The dashboard after first boot](assets/images/wiki/dashboard.png){ data-title="The dashboard after first boot" }


## 3. Check the board

On the Hardware page confirm the detected board, choose another one, or enter the pins manually, then save. See [Hardware](./hardware.md) and [Web interface](./web-interface.md).

![Hardware page](assets/images/wiki/hardware-page.png){ data-title="Hardware page" }


## 4. Set the network

Optionally set Wi-Fi, static IP and the device ID. Details: [Network](./network.md). Save, then reach the device by its new address or `<device-id>.local`.

![Network page](assets/images/wiki/network-page.png){ data-title="Network page" }


## 5. Connect Zigbee software

Set the radio role and UART in [Serial bridge and Zigbee radio](./serial-zigbee.md). Defaults: UART1 on TCP port 6638, UART2 on 6639.

| Software | Setting |
|---|---|
| Zigbee2MQTT | `port: tcp://<device-ip>:6638`, adapter `zstack` (TI) or `ember` (Silabs) |
| Home Assistant ZHA | `socket://<device-ip>:6638`, radio type ZNP (TI) or EZSP (Silabs) |

For MQTT and Home Assistant discovery of the gateway itself see [MQTT](./mqtt.md).

No Zigbee2MQTT or ZHA? The gateway can run the Zigbee network itself: open the **Zigbee** page, choose the UART and radio type in its *Settings* tab, then pair devices with **Permit join**. See [Zigbee coordinator](./zigbee.md).

![UART settings](assets/images/wiki/uarts-page.png){ data-title="UART settings" }


## 6. Update

- **From GitHub:** *Tools -> Firmware update -> Check / Install*. The device restarts into the loader, which downloads, checks and installs the release of your board variant, then starts it.
- **Local file:** *Tools -> ESP32 update: local file -> Upload via loader*. The device restarts into the loader; upload the app `xzg-<variant>-<tag>.bin` or the web files `-fs.bin` on its page.
- The check runs manually from the web UI, MQTT or API; automatic checking is off by default.

![Firmware update on the Tools page](assets/images/wiki/tools-firmware-update-card.png){ data-title="Firmware update on the Tools page" }


!!! note
    Radio firmware (CC26xx/EFR32) is not flashed by the gateway itself; use XZG-MT, see [Serial bridge](./serial-zigbee.md).
