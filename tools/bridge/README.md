# XZG migration bridge (skeleton)

Standalone ESP-IDF project (not part of the normal firmware build). Purpose: OTA migration of legacy XZG (Arduino) devices to
XZG_esp-idf. Only legacy **layout A** is targeted (nvs 0x9000/0x5000, app0 0x10000/0x140000, app1 0x150000/0x140000,
spiffs 0x290000/0x160000). The bridge must fit an A slot (hard limit 0x140000, design limit 0xC0000); `partitions_legacyA.csv`
is used for that size gate only.

## What exists (WP1)
- `main/legacy_import.{c,h}`: pure mapping layer. `legacy_import_to_json(ops, out)` reads the legacy Preferences namespaces
  (`network-config`, `system-config`, `mqtt-config`, `vpn-config`, `hw-config`) through `struct legacy_kv_ops` and builds the IDF JSON
  blobs (same keys as `main/config.c` / `main/board.c`; absent keys get the IDF defaults). Secrets are never logged:
  `legacy_import_print_masked()` replaces them with `***`. `legacy_erase_legacy_namespaces()` exists but is NOT called yet.
- `main/bridge_main.c`: inits NVS, dry-run import, prints the masked JSON, idles. No network, no writes.
- Mapping notes: IANA `timeZone` is copied as is (IDF `timesync.c` converts); ntpServ1/2 move to network-config; dropped: hostname,
  refreshLogs, upd*/autoIns, zbRole/zbFw, wifiPwr/wifiMode/IPv6, hn*; web login/password is mapped 1:1 (harmless, not required).
  hw-config: board name, eth pins/phy/clk, uart1 pins, baud = serialSpeed/9600, tcpPort = socketPort, role raw, misc pins.
  status 4 if `board_known` callback says the name is in boards.json, else 3 (UI asks to confirm). Legacy phyType index ->
  IDF name (Arduino enum order: LAN8720, TLK110, RTL8201, DP83848, DM9051, KSZ8041, KSZ8081) is **unverified** (no Arduino headers here).

## Build
    . ~/esp/idf_env_x64.sh
    cd tools/bridge && idf.py build      # cJSON comes from the espressif/cjson managed component

## Host test (no ESP headers)
    tools/bridge/test/run.sh              # uses ../managed_components after one build, or CJSON_DIR=<.../espressif__cjson/cJSON>

## Status / not done
Not covered: reading `/lfs2/configHw.json` (20240914 file-based hw config), network/HTTP, writer/finisher, partition rewrite,
flashing on a real legacy device (all unverified on hardware), CI size gate.
