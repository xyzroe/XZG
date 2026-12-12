#!/bin/sh
# Host tests of the IDF-free zigbee library code (no IDF needed): parser, hash, LRU, client state machine.
# Usage: tests/zigbee/run.sh            (env: CC, CJSON=/path/to/cJSON.c)
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$DIR/../.." && pwd)
CJSON=${CJSON:-}
[ -n "$CJSON" ] || CJSON="$ROOT/managed_components/espressif__cjson/cJSON/cJSON.c"
[ -f "$CJSON" ] || CJSON="$HOME/xzg_development/XZG_esp-idf/managed_components/espressif__cjson/cJSON/cJSON.c"
[ -f "$CJSON" ] || { echo "cJSON.c not found (build once or set CJSON=/path/cJSON.c)"; exit 2; }
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
INC="-I$DIR/stub -I$ROOT/components/xzg_zigbee/include -I$(dirname "$CJSON")"
LIB="$ROOT/components/xzg_zigbee/library"
CFLAGS="$INC -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined"
${CC:-cc} $INC -O1 -g -c -o "$OUT/cJSON.o" "$CJSON"
if [ -n "$ZBDB" ]; then     # optional: validate a dbgen.py output directory (ZBDB=/path/to/out/v1)
    ${CC:-cc} $CFLAGS -o "$OUT/checkdb" "$DIR/checkdb.c" "$LIB/zb_fmt.c" "$LIB/zb_lru.c" "$OUT/cJSON.o"
    "$OUT/checkdb" "$ZBDB"
fi
for t in fmt lru core; do
    [ -f "$DIR/test_$t.c" ] || continue
    SRC="$LIB/zb_fmt.c $LIB/zb_lru.c"
    [ $t = core ] && SRC="$SRC $LIB/zb_libcore.c $DIR/host_io.c"
    ${CC:-cc} $CFLAGS -o "$OUT/test_$t" "$DIR/test_$t.c" $SRC "$OUT/cJSON.o"
    "$OUT/test_$t"
done
echo "zigbee host tests: OK"
