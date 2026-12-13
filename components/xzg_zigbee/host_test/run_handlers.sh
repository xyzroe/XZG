#!/bin/sh
# Host tests for components/xzg_zigbee (line D: zcl, handlers, mqtt). No IDF needed.
# cJSON: $CJSON_DIR, else managed_components of this or the main checkout.
set -e
cd "$(dirname "$0")/.."
C=.
if [ -z "$CJSON_DIR" ]; then
  for d in managed_components/espressif__cjson/cJSON ../../managed_components/espressif__cjson/cJSON "$(git rev-parse --git-common-dir)/../managed_components/espressif__cjson/cJSON"; do
    [ -f "$d/cJSON.c" ] && CJSON_DIR=$d && break
  done
fi
[ -f "$CJSON_DIR/cJSON.c" ] || { echo "cJSON not found, set CJSON_DIR"; exit 2; }
OUT=${TMPDIR:-/tmp}/zb_host_tests
SAN="-g -fsanitize=address,undefined"
${CC:-cc} -c -w $SAN "$CJSON_DIR/cJSON.c" -o "$OUT.cjson.o"
${CC:-cc} -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Wno-unused-parameter $SAN \
  -I$C/include -I$C/zcl -I$C/handlers -I"$CJSON_DIR" \
  host_test/test_handlers.c $C/zcl/zcl.c $C/handlers/*.c $C/mqtt/zb_mqtt.c "$OUT.cjson.o" -lm -o "$OUT"
"$OUT"
