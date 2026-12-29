# Lifehacks

## Good to know

### Best channel for a Zigbee network

Keep Zigbee and Wi-Fi apart: use Zigbee channel 15 and Wi-Fi channels 1, 6 and 11 ([MetaGeek](https://support.metageek.com/hc/en-us/articles/203845040-ZigBee-and-Wi-Fi-Coexistence)). If 15 is crowded, Zigbee channels 20, 25 and 26 also sit between the common Wi-Fi channels.

![Wifi and Zigbee Channels](assets/images/wiki/2-4-ghz-channels.png)

More: [Choosing a WiFi Channel](https://support.metageek.com/hc/en-us/articles/201034400-Choosing-a-WiFi-Channel), [Why Channels 1, 6, and 11? (video)](https://support.metageek.com/hc/en-us/articles/216950047-Why-Channels-1-6-and-11-video-).

### mDNS Autodiscovery

- Open the web interface at `http://<device-id>.local`, for example `http://XZG-XXXX.local`. The Device ID (default `XZG-XXXX`, from the MAC) can be changed on the *General* page.
- The device announces `_xzg._tcp` (port 6638) with the Device ID as instance name, so [Zigbee2MQTT](https://www.zigbee2mqtt.io/guide/configuration/adapter-settings.html#mdns-zeroconf-discovery) can find it without an IP:

    ```yaml
    serial:
      port: mdns://XZG-XXXX
    ```

See also [Network](./network.md).

## Common errors

### Zigbee2MQTT: Error Network Commissioning Timeout (panID or extendedPanID already exists nearby)

Discussed in [Koenkk/zigbee2mqtt#10858](https://github.com/Koenkk/zigbee2mqtt/issues/10858) and [tube0013/tube_gateways#95](https://github.com/tube0013/tube_gateways/issues/95).

1. Zigbee2MQTT always uses the same default extended PAN ID unless you set one:

    ```yaml
    advanced:
      pan_id: GENERATE
      ext_pan_id: [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08]
      network_key: GENERATE
    ```

2. Start without the antenna, or unplug nearby routers for a moment.
3. Check the serial settings match your radio:

    ```yaml
    serial:
      port: tcp://192.168.1.105:6638
      adapter: zstack # zstack for TI Z-Stack radios, ember for Silabs EZSP radios
    ```

4. Test the radio with ZHA. If ZHA works, the problem is between Zigbee2MQTT and the radio firmware.
    1. Home Assistant → **Settings** → **Devices & Services** → **Add integration** → *Zigbee Home Automation* (not *Add Zigbee device*).
    2. Serial port: **Enter manually**.
    3. Radio type: `ZNP = Texas Instruments Z-Stack …` for TI boards, `EZSP` for Silicon Labs boards (e.g. ZB-GW03-V1.2, Sonoff Dongle-M).
    4. Serial device path `socket://192.168.1.105:6638` (your XZG IP); speed 115200 for Z-Stack (Sonoff Dongle-M: 921600); flow control does not matter.
    5. **Submit**, then **Erase network settings and form a new network**.
    6. Pair a test device.

See also [UARTs & serial bridge](./serial-zigbee.md) and the [FAQ](./faq.md).
