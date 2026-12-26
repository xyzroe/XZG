# Flash / app-slot size analysis (2026-11-30)

Note 2026-12-23: since the loader layout the app slot (`app0`) is 2176 KB on 4 MB flash (5632 KB / 12736 KB on 8 / 16 MB).
App 1,731,488 B (ESP32) = 77.7 % and 1,700,048 B (ESP32-S3) = 76.3 % of the 4 MB slot; the permanent loader takes
786,432 B (86.2 % / 87.4 % used); CI gates at 90 %. Current numbers: [STORAGE_AND_UPDATES.md](../STORAGE_AND_UPDATES.md), section 6.

Baseline before the 2026-12-01 changes. Build: ESP-IDF 6.1.1, esp32, `-Og` (CONFIG_COMPILER_OPTIMIZATION_DEBUG), assertions level 2.
App binary 0x1820b0 (1.58 MB), smallest app partition 0x190000 -> 3% free (0xdf50).

## Where the bytes are (flash code / flash data)
| Component | Code | Data |
|---|---|---|
| Wi-Fi: net80211 148K, wpa_supplicant 80K, pp 62K, phy 35K | ~325K | ~23K |
| String pool (merged .rodata.str1, shows under libesp_stdio.a in the map) | - | 150K |
| tfpsacrypto 106K + mbedtls 24K | 130K | 18K |
| lwip | 107K | 4K |
| BLE: libbt 90K, btdm_app 52K, xzg_btproxy_esphome 26K | ~168K | ~4K |
| main | 71K | 6K |
| mdns 38K, littlefs 30K, eth 23K, wireguard 19K, http_server 16K, nvs 16K | | |

.flash.text 1.21 MB, .flash.rodata 249 KB (printf/log formats ~69K, English text ~46K, identifiers ~36K, assert text+file names ~26K).
Method: `python -m esp_idf_size --archives build/XZG_esp-idf.map`, `--archive_details`, `xtensa-esp32-elf-objcopy --only-section=.flash.rodata` + `strings`.

## Measured experiment
Same sources with `CONFIG_COMPILER_OPTIMIZATION_SIZE=y` + `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT=y`
(separate build dir `-B /tmp/build-os -D SDKCONFIG=/tmp/sdkconfig.os`): binary 0x150280 -> **-204 KB, 16% free**.
Not flashed, bridge/UART/WS speed not measured. The split between the two flags was not measured.
Cost: assert prints no text.

## Proposals
1. DONE (2026-12-01): `-Os` (-142 KB, speed unchanged on OLIZIG). Silent asserts (a further -69 KB) NOT applied yet. Bridge speed measured on OLIZIG only, not on UZG-01 / ZB-GW03.
2. DONE in part: TLS stays (https downloads, stats, mqtts/wss planned). Trimmed only unused mbedtls parts and set the cert bundle to CMN. Still open: SSL_RENEGOTIATION, SSL_CACHE, ALL_ALERT_MESSAGES (TLS-side, small), measure first.
3. WPA3/SAE-PK off (~20-30K, estimate); WPA2/WPA3-transition routers keep working, WPA3-only ones do not.
4. Log strings: LOG_MAXIMUM_LEVEL=WARN drops INFO strings but our netlog needs them; only after 1-3.
5. BLE as a separate firmware variant (~170K code, ~70K heap) for boards with WG/Wi-Fi.

## Other findings
- Node name bug: `make_device_id()` ran after `bt_proxy_glue_start()`, so every board advertised `xzg-ble`; fixed (f77ba69).
- Pairing: Just Works bonding via NimBLE SM + NVS store; clear-cache is a no-op (no GATT cache kept). Pairing untested on real peripherals.
- Scanner mode ACTIVE/PASSIVE from HA verified with aioesphomeapi; feature flags now 0x7F.
- Warnings in main removed (dead code); IDF component warnings untouched.

## mbedTLS trim (2026-12-01, applied in sdkconfig.defaults)
TLS client, https, mqtts/wss and the cert bundle STAY (planned: GitHub downloads, stats, user MQTT over SSL).
Off: Wi-Fi Enterprise (EAP), self-test, FS_IO, PEM_WRITE, X509 CRL/CSR, secp256k1/brainpool, CFB/OFB/XTS. Kept: PK_WRITE (wpa_supplicant needs it), CMAC, 256r1/384r1/521r1.
Result with TLS: 0x1820b0 -> 1576400 B (-4.8 KB). (Experiment with TLS fully removed: -58 KB, dropped as we need TLS.)

## Flag split, measured (TLS on, app partition 1638400 B)
| Variant | Size | vs base | Free |
|---|---|---|---|
| base (-Og, asserts with text) | 1576400 | - | 3.8% |
| -Os only | 1434752 | -141.6 KB | 12.4% |
| silent asserts only | 1506992 | -69.4 KB | 8.0% |
| -Os + silent | 1372320 | -204.1 KB | 16.2% |

## Applied (2026-12-01)
`-Os` + CMN cert bundle (66 KB -> 16 KB) in sdkconfig.defaults; asserts keep text. App 1434752 B (image is padded to 64 KB, so the bundle saving hides in the padding; real headroom is larger than the .bin size shows). NB: the repo `sdkconfig` is untracked and does NOT pick up changed defaults; delete it (or `idf.py fullclean` + rm) after editing sdkconfig.defaults.
Speed (tools/test/bridge_bench.py, OLIZIG, ETH): -Og ZNP ping med 30.0 / p95 39.0 ms, http api med 57 ms; -Os ZNP ping med 30.0 / p95 32 ms, http api med 43-49 ms. No slowdown.
Open: `bridge_test.py --bsl` gets no autobaud reply (then 409) on OLIZIG with BOTH -Og and -Os builds, so unrelated to this change; to investigate separately.
