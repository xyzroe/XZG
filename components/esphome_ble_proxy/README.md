# esphome_ble_proxy

ESPHome Bluetooth proxy for ESP32 on ESP-IDF (NimBLE). Home Assistant connects over the ESPHome native API
(TCP :6053, optional Noise encryption) and uses the ESP32 as a remote Bluetooth adapter:

- raw advertisement forwarding with RSSI filter, de-duplication, rate limit, allow/deny lists and batching
- active GATT connections: services, read, write, notify, pair / unpair / clear cache (Just Works bonding)
- scanner mode (passive/active) switchable from Home Assistant
- diagnostic entities (scanning switch, advert rate, dropped adverts, connections, uptime, free heap, clients)
- optional mDNS `_esphomelib._tcp` advertisement for auto-discovery

The component has **no UI, no storage and no network-stack policy**: your application fills a config struct
(from NVS, Kconfig, a web page, ...) and calls one function.

## Usage

```c
#include "esphome_ble_proxy.h"

// after the network stack is up (Wi-Fi/Ethernet netif initialised)
esphome_ble_proxy_config_t cfg = ESPHOME_BLE_PROXY_CONFIG_DEFAULT();
cfg.node_name = "living-room-proxy";
cfg.rssi_min = -95;
ESP_ERROR_CHECK(esphome_ble_proxy_start(&cfg));

// after mdns_init(): lets Home Assistant discover the proxy
esphome_ble_proxy_mdns_register();
```

If the feature is switched off in your application, call `esphome_ble_proxy_release_memory()` early in
`app_main()`: it gives about 100 KB of Bluetooth controller DRAM back to the heap (until the next reboot).

Status for your own UI: `esphome_ble_proxy_get_status()`, `esphome_ble_proxy_get_devices()`.
Connection filter (IP allow lists, ...): `cfg.accept_cb`.

## Requirements

- ESP-IDF >= 6.1, target `esp32` (other targets: untested), NimBLE enabled (`CONFIG_BT_NIMBLE_ENABLED=y`, `CONFIG_BT_CONTROLLER_ENABLED=y`)
- `espressif/mdns` (pulled automatically; set `CONFIG_ESPHOME_BLE_PROXY_MDNS=n` to skip the mDNS code)
- RAM: about 40 KB heap for the API server + Bluetooth stack; Wi-Fi/Ethernet and other services share the rest

## Kconfig

`ESPHOME_BLE_PROXY_MAX_CLIENTS`, `ESPHOME_BLE_PROXY_TX_QUEUE`, `ESPHOME_BLE_PROXY_TASK_STACK`,
`ESPHOME_BLE_PROXY_TASK_PRIORITY`, `ESPHOME_BLE_PROXY_MDNS`.

## Tests

- `host_test/`: protocol buffers, framing, messages, filter, Noise (against a `noiseprotocol` client), API server with a fake GATT backend (`make -f Makefile.*`).
- `py_test/`: end-to-end checks against a real device or the host server with `aioesphomeapi`/`bleak` (see its README).

## Known limitations

- Noise (encrypted API) is host-verified only; on the ESP32 PSA backend the handshake currently fails (`noise hs fail -3`).
- Pairing is untested on real peripherals.
- The ESPHome API level in `ESPHOME_BLE_PROXY_API_VERSION` has to be raised when Home Assistant raises its minimum.

## License

MIT
