#!/bin/sh
# Host unit test; no ESP headers. cJSON comes from the espressif/cjson managed component (IDF 6.x no longer ships it):
# CJSON_DIR=<dir with cJSON.c, e.g. .../espressif__cjson/cJSON>, else ../managed_components (after one `idf.py build`), else the repo-root managed_components.
set -e
cd "$(dirname "$0")"
CJ="${CJSON_DIR:-}"
if [ -z "$CJ" ]; then
  for d in ../managed_components/espressif__cjson ../../../managed_components/espressif__cjson; do
    [ -f "$d/cJSON/cJSON.c" ] && CJ="$d/cJSON" && break
  done
fi
[ -f "$CJ/cJSON.c" ] || { echo "cJSON.c not found; set CJSON_DIR or build once (idf.py build)"; exit 2; }
OUT="${TMPDIR:-/tmp}/bridge_test_import"
cc -std=c11 -w -g -c -I"$CJ" "$CJ/cJSON.c" -o "$OUT.cjson.o"   # third-party: no -Werror
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_import.c ../main/legacy_import.c "$OUT.cjson.o" -o "$OUT"
"$OUT"

# real-device fixture (sanitized Olizig .87 NVS + configHw.json)
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_fixture.c ../main/legacy_import.c "$OUT.cjson.o" -o "$OUT.fixture"

# board resolve (Multi_N -> candidates)
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_boards.c ../main/legacy_boards.c "$OUT.cjson.o" -o "$OUT.boards"
"$OUT.boards"
"$OUT.fixture"

# flash plan (pure); otadata CRC checked against IDF's host esp_rom_crc32_le
IDF="${IDF_PATH:-$HOME/esp/v6.1.1}"
cc -std=c11 -w -g -c -I"$IDF/components/esp_rom/include" "$IDF/components/esp_rom/linux/esp_rom_crc.c" -o "$OUT.crc.o"
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main test_plan.c ../main/flash_plan.c "$OUT.crc.o" -o "$OUT.plan"
"$OUT.plan"

# manifest parsing, URL rules, image header checks, state machine (pure)
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_manifest.c ../main/manifest.c ../main/bridge_sm.c "$OUT.cjson.o" -o "$OUT.manifest"
"$OUT.manifest"

# certs partition format + roots (needs OpenSSL headers; MacPorts /opt/local or system)
OSSL="${OPENSSL_DIR:-/opt/local}"
python3 ../mkcerts.py ../certs/loader_roots.pem "$OUT.certs.bin" >/dev/null
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$OSSL/include" -L"$OSSL/lib" \
   test_certs.c ../main/certs_fmt.c -lcrypto -o "$OUT.certs"
"$OUT.certs" "$OUT.certs.bin"

# bridge: the real flash writer and sequence on an emulated chip, power cut inside every erase / program / NVS write
INC="$OUT.inc"; rm -rf "$INC"; mkdir -p "$INC/esp_private" "$INC/hal" "$INC/soc" "$INC/freertos" "$INC/esp_flash_chips"
for h in esp_attr esp_flash esp_ota_ops esp_rom_md5 esp_rom_spiflash esp_rom_sys esp_rom_serial_output esp_app_format esp_private/cache_utils hal/wdt_hal \
         soc/timer_group_struct soc/gpio_reg freertos/FreeRTOS freertos/task sdkconfig nvs esp_chip_info esp_cpu esp_flash_chips/esp_flash_types; do echo '#include "sim.h"' > "$INC/$h.h"; done
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-deprecated-declarations -Wno-unknown-warning-option -Wno-clobbered -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-parameter \
   -g -fsanitize=address,undefined -I. -I"$INC" -Istubs -I../main -I"$CJ" -I"$OSSL/include" -L"$OSSL/lib" \
   test_bridge_flash.c ../main/flash_writer.c ../main/bridge_core.c ../main/flash_plan.c ../main/certs_fmt.c -lcrypto -o "$OUT.flash"
"$OUT.flash"

# loader: decisions, token, URLs, manifest schema 2; installs on an emulated flash (all three tables, `persist` untouched)
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_loader_logic.c ../main/loader_manifest.c ../main/manifest.c "$OUT.cjson.o" -o "$OUT.ldr"
"$OUT.ldr"
for chip in 0 9; do
  cc -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Wno-deprecated-declarations -g -fsanitize=address,undefined -DBR_CHIP_ID=$chip -Istubs -I../main -I"$CJ" -I"$OSSL/include" -L"$OSSL/lib" \
     test_loader_install.c ../main/loader_install.c ../main/manifest.c "$OUT.cjson.o" -lcrypto -o "$OUT.ldri"
  "$OUT.ldri"
done
