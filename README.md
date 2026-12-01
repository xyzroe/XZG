# XZG_esp-idf

ESP-IDF v6.1 (plain C) port of the [XZG](https://github.com/xyzroe/XZG) Zigbee / serial gateway firmware. Work in progress: web UI, Ethernet/Wi-Fi, UART bridge with radio roles, MQTT/HA, WireGuard, netlog, OTA, backup/restore, crash dump and MT bridge work; web login and radio-firmware update from URL are open.

- Build, environment, layout: [AGENTS.md](AGENTS.md)
- Port status and remaining work: [docs/PORT_SCOPE.md](docs/PORT_SCOPE.md)
- Test hardware and procedures: [docs/TESTBENCH.md](docs/TESTBENCH.md)
- BLE proxy (ESPHome Bluetooth proxy for Home Assistant): [docs/BLE_PROXY_PLAN.md](docs/BLE_PROXY_PLAN.md), protocol [docs/BLE_PROXY_PROTOCOL.md](docs/BLE_PROXY_PROTOCOL.md)
- Flash/app-slot size analysis (-Os, mbedTLS, what is left to trim): [docs/SIZE_ANALYSIS.md](docs/SIZE_ANALYSIS.md)
- Radio plan: [docs/RADIO_SUPPORT_PLAN.md](docs/RADIO_SUPPORT_PLAN.md) · heap: [docs/HEAP_ANALYSIS.md](docs/HEAP_ANALYSIS.md)
- Web-only work: `node tools/web/devserver.mjs <device-ip> 3000` (details in AGENTS.md)

```bash
arch -arm64 /bin/bash -c '. tools/idf_env.sh && idf.py build'
```
