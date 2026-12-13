# Changelog

## Unreleased

- Library tooling and CI moved into the component: `tools/` (dbgen, dbci, check_handlers, libserver, logrecv) and `.github/workflows/zigbee-db.yml`; `run_dbci.sh` / `run_libclient.sh` no longer need the host repository.

## 0.1.0

- First standalone release of the component (extracted from XZG_esp-idf).
- Z-Stack and EZSP drivers, UART and TCP transports, device DB, interview, groups, diagnostics.
- ZCL handlers (common, Tuya, LUMI), device library client, MQTT, Home Assistant and HOMEd discovery, REST API.
- Host tests and a minimal example project.
