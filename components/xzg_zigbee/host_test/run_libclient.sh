#!/bin/sh
# Host test of library/libclient.c against libserver.py serving a fresh dbgen.py build (v2 chain):
# cold cache = each level downloaded once (<= 7 requests), warm cache in a new process = 1 request (root 304).
# HOMED_SRC = homed-service-zigbee clone (default ~/scratch/homed-zigbee-src).
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
T="$DIR/../../../tools/zigbee"
[ -d "$T" ] || { echo "SKIP (needs the XZG monorepo tools/zigbee)"; exit 0; }
UP=${HOMED_SRC:-$HOME/scratch/homed-zigbee-src}
SRC="$UP/deploy/data/usr/share/homed-zigbee"
[ -n "$(ls "$SRC"/*.json 2>/dev/null)" ] || { echo "libclient: SKIP (no homed-service-zigbee at $UP)"; exit 0; }
W=$(mktemp -d)
python3 "$T/dbgen.py" --src "$SRC" --out "$W/db" --quiet > /dev/null
PORT=$(python3 -c "import socket; s=socket.socket(); s.bind(('127.0.0.1',0)); print(s.getsockname()[1])")
python3 "$T/libserver.py" --dir "$W/db" --port "$PORT" > "$W/srv.log" 2>&1 &
SRV=$!
trap 'kill $SRV 2>/dev/null; rm -rf "$W"' EXIT
make -s -C "$DIR" libclient > /dev/null
sleep 1
LIB=http://127.0.0.1:$PORT "$DIR/build/test_libclient" "$W/cache" > "$W/cold.log" 2>&1 || { cat "$W/cold.log"; exit 1; }
LIB=http://127.0.0.1:$PORT "$DIR/build/test_libclient" "$W/cache" warm > "$W/warm.log" 2>&1 || { cat "$W/warm.log"; exit 1; }
echo "libclient: OK ($(tail -1 "$W/cold.log"); $(tail -1 "$W/warm.log"))"
