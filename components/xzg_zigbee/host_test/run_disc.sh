#!/bin/sh
# Host tests of the HA discovery (line E: mqtt/disc_ha.c): golden configs of real devices, generic mode, queue.
# No IDF needed. cJSON: $CJSON_DIR, else managed_components of this or the main checkout.
set -e
cd "$(dirname "$0")/.."
C=.
if [ -z "$CJSON_DIR" ]; then
  for d in managed_components/espressif__cjson/cJSON ../../managed_components/espressif__cjson/cJSON "$(git rev-parse --git-common-dir)/../managed_components/espressif__cjson/cJSON" \
           "$HOME/xzg_development/XZG_esp-idf/managed_components/espressif__cjson/cJSON"; do
    [ -f "$d/cJSON.c" ] && CJSON_DIR=$d && break
  done
fi
[ -f "$CJSON_DIR/cJSON.c" ] || { echo "cJSON not found, set CJSON_DIR"; exit 2; }
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
SAN="-g -fsanitize=address,undefined"
${CC:-cc} -c -w $SAN "$CJSON_DIR/cJSON.c" -o "$OUT.cjson.o"
${CC:-cc} -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter $SAN \
  -I$C/include -I$C/zcl -I$C/handlers -Ihost_test/stub -I"$CJSON_DIR" \
  host_test/test_disc_ha.c $C/mqtt/disc_ha.c $C/mqtt/zb_mqtt.c $C/library/zb_fmt.c $C/zcl/zcl.c $C/handlers/*.c "$OUT.cjson.o" -lm -o "$OUT/test_disc"
"$OUT/test_disc" "$@"
