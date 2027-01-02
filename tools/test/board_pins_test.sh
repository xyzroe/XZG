#!/bin/sh
# Host test of the pin table and the pin check (main/pins.c), with every profile of websrc/boards/boards.json.
# Run: tools/test/board_pins_test.sh [dir with cJSON.c]   (default: managed_components, else fetched by fetch_deps.sh)
# pins.c is compiled as it is; the config types (main/config.h) and the board JSON code (main/board.c) are cut out of the sources.
set -eu
CJ=$("$(dirname "$0")/fetch_deps.sh" cjson "${1:-}") || exit 2
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
# all typedefs from the start of config.h up to ThisConfigStruct
awk '/^typedef /{p=1} p&&/^} (updInfoType|LEDControl|LEDSettings|LED_t);/{p=0; b=""; next}
     p{b=b $0 "\n"} p&&/^}/{printf "%s", b; b=""; p=0} /^} ThisConfigStruct;/{exit}' main/config.h > "$T/types.inc"
awk '/^static const char \*phyNames/{p=1} /^cJSON \*boards_load/{exit} p{print}' main/board.c > "$T/board.inc"
grep -q '} ThisConfigStruct;' "$T/types.inc" && grep -q '^void board_cfg_to_json' "$T/board.inc"
mkdir "$T/soc"; : > "$T/soc/soc_caps.h"
for chip in ESP32 ESP32S3; do
    cc -std=gnu11 -Wall -Wextra -Wno-sign-compare -Wno-deprecated-declarations -g -fsanitize=address,undefined \
       -fno-sanitize-recover=all -DTEST_$chip -I "$T" -I main -I "$CJ" -o "$T/t" tools/test/board_pins_test.c "$CJ/cJSON.c"
    "$T/t" websrc/boards/boards.json
done
