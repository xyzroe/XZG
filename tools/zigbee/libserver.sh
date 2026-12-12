#!/bin/sh
# Local test server for the zigbee device library: builds the library when needed and serves it.
# Usage: tools/zigbee/libserver.sh [port] [out-dir] [libserver.py options]   (default 8099 /tmp/zbdb)
DIR=$(cd "$(dirname "$0")" && pwd)
PORT=$1
OUT=$2
[ -n "$PORT" ] || PORT=8099
[ -n "$OUT" ] || OUT=/tmp/zbdb
[ $# -gt 1 ] && shift 2
if [ ! -f "$OUT/v1/index.json" ]; then python3 "$DIR/dbgen.py" --out "$OUT" --quiet || exit 1; fi
echo "index: $(python3 -c "import json;print(json.load(open('$OUT/v1/index.json'))['count'])") descriptions in $OUT"
exec python3 "$DIR/libserver.py" --dir "$OUT" --port "$PORT" "$@"
