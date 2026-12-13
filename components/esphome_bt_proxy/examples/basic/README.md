# basic example

Minimal ESPHome Bluetooth proxy over Wi-Fi (ESP32).

```sh
idf.py set-target esp32
idf.py menuconfig      # Example -> Wi-Fi SSID / password
idf.py build flash monitor
```

Then add the device in Home Assistant (ESPHome integration, host = device IP, port 6053; it is also discovered via mDNS).
