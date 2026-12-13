#!/bin/sh
# Host test of the HOMEd discovery (mqtt/disc_homed.c): golden device definitions + publish logic. No IDF needed.
# Usage: tests/zigbee/run_homed.sh            (env: CC, CJSON=/path/to/cJSON.c;  arg --dump rewrites the golden files)
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$DIR/../.." && pwd)
CJSON=${CJSON:-}
[ -n "$CJSON" ] || CJSON="$ROOT/managed_components/espressif__cjson/cJSON/cJSON.c"
[ -f "$CJSON" ] || CJSON="$HOME/xzg_development/XZG_esp-idf/managed_components/espressif__cjson/cJSON/cJSON.c"
[ -f "$CJSON" ] || { echo "cJSON.c not found (build once or set CJSON=/path/cJSON.c)"; exit 2; }
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
C="$ROOT/components/xzg_zigbee"
INC="-I$C/include -I$C/zcl -I$C/handlers -I$DIR/stub -I$(dirname "$CJSON")"
CFLAGS="$INC -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -O1 -g -fsanitize=address,undefined"
${CC:-cc} $CFLAGS -c -w -o "$OUT/cJSON.o" "$CJSON"
${CC:-cc} $CFLAGS -o "$OUT/test_disc_homed" "$DIR/test_disc_homed.c" "$C/mqtt/disc_homed.c" "$C/mqtt/zb_mqtt.c" "$C/library/zb_fmt.c" "$C/zcl/zcl.c" $C/handlers/*.c "$OUT/cJSON.o" -lm
cd "$ROOT" && "$OUT/test_disc_homed" "$@"
