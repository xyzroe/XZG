# XZG_esp-idf

ESP-IDF v6.1 (plain C) port of the [XZG](https://github.com/xyzroe/XZG) Zigbee / serial gateway firmware. Work in progress: web UI, Ethernet/Wi-Fi, UART bridge with radio roles, MQTT/HA, WireGuard, netlog, OTA, backup/restore, crash dump and MT bridge work; web login and radio-firmware update from URL are open.

- Build, environment, layout: [AGENTS.md](AGENTS.md)
- Flash layout, `persist` partition, loader, update flow, variants, limits: [docs/STORAGE_AND_UPDATES.md](docs/STORAGE_AND_UPDATES.md) - tables [docs/PARTITIONS.md](docs/PARTITIONS.md), loader [docs/LOADER.md](docs/LOADER.md), updater [docs/OTA_UPDATE.md](docs/OTA_UPDATE.md)
- Migration from legacy XZG (Arduino): [docs/MIGRATION_FROM_LEGACY_XZG.md](docs/MIGRATION_FROM_LEGACY_XZG.md)
- Web-only work: `node tools/web/devserver.mjs <device-ip> 3000` (details in AGENTS.md)

```bash
arch -arm64 /bin/bash -c '. tools/idf_env.sh && idf.py build'
```
