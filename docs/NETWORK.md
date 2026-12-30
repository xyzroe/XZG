# Network settings

The Network page (`/network`) holds Ethernet, Wi-Fi client, access point and IPv6 settings ([IPV6.md](IPV6.md)).
Saving restarts the device, except when only the Wi-Fi TX power changed.

## Wi-Fi TX power

Wi-Fi card → **Wi-Fi TX power**: Default, 20, 17, 15, 13, 11, 8, 5 or 2 dBm.

- Default (`wifiPwr` = 0) keeps the driver default (about 20 dBm), the behaviour before this setting existed.
- A lower value means less interference with the Zigbee radio on the same board (both use 2.4 GHz), and less range.
  Too low and the Wi-Fi link drops. Lower it step by step and watch the RSSI.
- It applies to the client and the access point, right after saving (no reboot), and again after every Wi-Fi start.
- The Wi-Fi status card shows the power the driver really uses (**TX power**); the status API gives it as `wifiTxp`
  in 0.25 dBm units (`32` = 8 dBm, `-1` = Wi-Fi off). The driver rounds to its own steps.
- Stored as `wifiPwr` (dBm, 2..20, 0 = default) in the network settings and in the backup. A backup without the key
  restores as Default.
