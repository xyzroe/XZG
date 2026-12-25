#!/bin/sh
# Host unit test of board_pins_check(): the function (main/board.c) and the config types (main/config.h) are cut out of
# the sources, so the shipped code is tested, not a copy.  Run: tools/test/board_pins_test.sh
set -eu
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
# all typedefs from the start of config.h up to ThisConfigStruct
awk '/^typedef /{p=1} p&&/^} (updInfoType|LEDControl|LEDSettings|LED_t);/{p=0; b=""; next}
     p{b=b $0 "\n"} p&&/^}/{printf "%s", b; b=""; p=0} /^} ThisConfigStruct;/{exit}' main/config.h > "$T/types.inc"
awk '/^const char \*board_pins_check\(/{p=1} p{print} p&&/^}/{exit}' main/board.c > "$T/check.inc"
grep -q '} ThisConfigStruct;' "$T/types.inc" && grep -q 'return NULL;' "$T/check.inc"
CF="-std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -fno-sanitize-recover=all -I $T"
cc $CF -o "$T/t" tools/test/board_pins_test.c && "$T/t"
# the same code with a table that is too small: must answer with an error, not write past it or skip a pin
sed 's/used\[32\]/used[24]/' "$T/check.inc" > "$T/small.inc"
if cmp -s "$T/check.inc" "$T/small.inc"; then echo "table size not found in board.c, update this script"; exit 1; fi
mv "$T/small.inc" "$T/check.inc"
cc $CF -DSMALL_TABLE -o "$T/s" tools/test/board_pins_test.c && "$T/s"
