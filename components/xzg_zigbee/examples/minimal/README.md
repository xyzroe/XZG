# minimal example

Starts the coordinator on UART1 (pins 17/18, 115200 baud) with a Z-Stack radio. No Wi-Fi, MQTT or web server:
connect those through the hook tables described in the component README.

```sh
idf.py set-target esp32s3
idf.py build
```
