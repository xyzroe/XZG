<div align="center">

# xzg_zigbee

**Local Zigbee coordinator for ESP-IDF: the Zigbee stack runs on a TI Z-Stack or Silicon Labs EZSP radio, everything above it runs on the ESP32.**

![ESP-IDF](https://img.shields.io/badge/ESP--IDF-%E2%89%A5%206.1-red)
![Targets](https://img.shields.io/badge/targets-ESP32%20%7C%20ESP32--S3-blue)
![Version](https://img.shields.io/badge/version-0.1.0-green)
![License](https://img.shields.io/badge/license-GPL--3.0-orange)

</div>

## 📖 About

`xzg_zigbee` turns an ESP32 / ESP32-S3 into the brain of a Zigbee network. The radio (a CC26x2 / CC1352 running Z-Stack 3.x.0, or a
Silicon Labs EmberZNet NCP speaking EZSP over ASH) is attached over a UART or a TCP socket (serial-to-network bridge); the component
drives it, keeps the device database, interviews devices, translates ZCL into homed-style properties/actions and publishes them over
MQTT with Home Assistant and HOMEd discovery. A small REST API lets a web UI manage the network.

It is written from scratch in C and modelled on [u236/homed-service-zigbee](https://github.com/u236/homed-service-zigbee) (GPL-3.0);
names of properties, actions and exposes follow homed. Device descriptions are not compiled in: they are downloaded on demand from a
device library (see [docs/ZIGBEE_LIBRARY.md](docs/ZIGBEE_LIBRARY.md)).

The component has **no dependency on the application**. The application passes a config struct and a few hook tables, see
[Integration API](#-integration-api).

## ✨ Features

- Radio drivers: **Z-Stack (MT)** and **EZSP v8+ (ASH)**, selected at run time
- Transports: **UART** (optionally RTS/CTS) and **TCP** (`tcp://host:port`), with hardware-reset callback
- Network formation, permit join, device interview, rename / remove / re-interview, groups, binding and reporting setup
- ZCL codec and property/action handlers (common, Tuya, LUMI) with homed names
- Device library client with file cache, LRU table and negative cache (library format v2)
- MQTT state / set / cmd / event / availability topics
- Home Assistant MQTT discovery and HOMEd custom device definitions
- REST `/api/zigbee/*` for `esp_http_server`, diagnostics and network map
- IDF-free parts are covered by host tests (no hardware needed)

## 📡 Supported adapters

| Adapter | Status |
|---|---|
| TI Z-Stack 3.x.0 (CC2652 / CC1352), `ZB_ADP_ZSTACK` | implemented (`adapter/zstack.c`, `mt.c`) |
| Silicon Labs EmberZNet, EZSP v8+ over ASH, `ZB_ADP_EZSP` | implemented (`adapter/ezsp.c`, `ash.c`); checked with EZSP v13 and v19 NCPs |
| ZBOSS, Zigate, ESP Zigbee | enum values reserved, no driver |

Supported chips: **ESP32-S3** (device records in PSRAM when available) and **ESP32** (internal heap, needs a large app partition,
see the Kconfig help).

## 🚀 Quick start

Use the component from the ESP Component Registry (once published) or as a local component:

```yaml
dependencies:
  xyzroe/xzg_zigbee: "^0.1.0"
```

Enable it with `CONFIG_XZG_ZIGBEE=y` (the component compiles nothing otherwise). A complete minimal project is in
[examples/minimal](examples/minimal):

```sh
cd examples/minimal
idf.py set-target esp32s3
idf.py build
```

## 🏗 Architecture

```
 application (Wi-Fi / Ethernet, HTTP server, MQTT client, settings)
      |  xzg_zigbee_start(cfg) + hook tables (zb_http_hooks_t, zb_mqtt_io_t, zb_disc_io_t, ...)
 +----+------------------------------------------------------------------+
 | api/      REST            mqtt/   state, set/cmd, HA + HOMEd discovery |
 | handlers/ + zcl/  properties / actions       library/  device library  |
 | src/ + core/  zb_core task, device DB, interview, ZDO, groups, network |
 | adapter/  Z-Stack MT | EZSP+ASH           transport/  UART | TCP       |
 +-----------------------------------------------------------------------+
      radio: CC26x2 / CC1352 (Z-Stack)  or  EFR32 (EZSP)
```

Everything above `adapter/` runs in one task (`zb_core`); other tasks only post to its queue. Details and contracts:
[docs/ZIGBEE_INTERFACES.md](docs/ZIGBEE_INTERFACES.md), debugging: [docs/ZIGBEE_DEBUG.md](docs/ZIGBEE_DEBUG.md).

## ⚙️ Kconfig

| Symbol | Default | Meaning |
|---|---|---|
| `XZG_ZIGBEE` | n | build the component |
| `XZG_ZIGBEE_QUEUE_LEN` | 32 | core event queue length |
| `XZG_ZIGBEE_MAX_DEVICES` | 400 with PSRAM, else 64 | upper bound of the configurable device count |

## 🔌 Integration API

- `xzg_zigbee.h`: `xzg_zigbee_start(const xzg_zigbee_config_t *)` (adapter, transport, channel, library URL, max devices),
  `xzg_zigbee_status_json()`
- `xzg_zigbee_port.h`: host-provided weak hooks (`zb_sse_send` for server-sent events)
- `zb_http.h`: `zb_http_set_hooks()` (access check, config getter) and `zb_http_register(httpd_handle_t)`
- `zb_mqtt.h`, `zb_disc.h`, `disc_homed.h`: MQTT transport, discovery and HOMEd settings are passed in as function tables
  (`zb_mqtt_set_io`, `zb_disc_set_io`, `zb_disc_homed_set_io`, ...), so the component never owns the MQTT client
- `zb_ash_codec.h`: ASH framing and EZSP split primitives (pure C, usable by the host for radio probing)

## 🧪 Tests

Host tests need only a C compiler and a cJSON source tree (`managed_components/espressif__cjson` or `CJSON_DIR` / `CJSON`):

```sh
sh host_test/run.sh        # codec, EZSP/ASH, groups, handlers, discovery goldens, library
```

`run_dbci.sh` and `run_libclient.sh` use the tools in `tools/` and need a clone of
[u236/homed-service-zigbee](https://github.com/u236/homed-service-zigbee) (`HOMED_SRC`, default `~/scratch/homed-zigbee-src`)
and of `u236/homed-common` (`HOMED_COMMON`); without the clone they print SKIP.

## 📚 Device library and the `zigbee-db` branch

The device descriptions come from HOMEd's `homed-service-zigbee` and are **not stored in the firmware**. The workflow
`.github/workflows/zigbee-db.yml` (nightly, manual dispatch, push to `tools/**` / `handlers/**`) builds them with
`tools/dbci.py` (`dbgen.py` + `check_handlers.py`, upstream pinned in `tools/upstream.env`) and publishes the result as
static files to the orphan branch **`zigbee-db`** of this repository (target repo/branch are configurable, see
[docs/ZIGBEE_LIBRARY.md](docs/ZIGBEE_LIBRARY.md)). The branch holds `v2/index.json` -> `v2/m/<manufacturer hash>.json` ->
`v2/d/<content hash>.json` (`v1/` for older firmware), `meta.json`, `coverage.json`, `report.md`.

The firmware downloads it on demand (setting `libUrl` / `zbLibUrl`, empty = generic devices only) from
`https://raw.githubusercontent.com/<owner>/<repo>/zigbee-db` (no trailing slash; the repository must be public) and caches
it. For local work: `sh tools/libserver.sh 8099` builds and serves the library, then `libUrl = http://<host>:8099`.

Tools: `dbgen.py`, `dbci.py`, `check_handlers.py`, `libserver.py` / `libserver.sh` / `dbserve.py` (test server), `logrecv.py`
(+ launchd plist, UDP debug log receiver), `upstream.env` (pin).

## 📄 License

GPL-3.0, see [LICENSE](LICENSE).
