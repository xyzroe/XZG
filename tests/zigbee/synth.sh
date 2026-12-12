#!/bin/sh
# Synthetic stage-1 end-to-end test: fake ZNP (fake_znp.py) + library server -> harness.
# Needs a library server: tools/zigbee/libserver.sh 8099 (LIB=http://127.0.0.1:8099).
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
LIB=${LIB:-http://127.0.0.1:8099}
make -s -C "$DIR" harness
python3 "$DIR/fake_znp.py" 6639 > /tmp/zb_synth_znp.log 2>&1 & ZP=$!
trap 'kill $ZP 2>/dev/null' EXIT
sleep 1
W=$(mktemp -d)
"$DIR/build/harness" -u tcp://127.0.0.1:6639 -d "$W" -l "$LIB" -p 60 -t 16 -s 'a4c138000000beef/set={"status":"on"}' > "$W/run1.log" 2>&1
"$DIR/build/harness" -u tcp://127.0.0.1:6639 -d "$W" -l "$LIB" -t 3 > "$W/run2.log" 2>&1
fail=0
chk() { if grep -q "$2" "$W/$1"; then echo "ok   $3"; else echo "FAIL $3"; fail=1; fi; }
chk run1.log 'start (form): ok' 'network formed'
chk run1.log 'permit join 60 s' 'permit join'
chk run1.log 'joined nwk 4d2a (annce)' 'device announce'
chk run1.log 'interview done: "_TZ3000_okaz9tjs" / "TS011F"' 'interview (node/active/simple desc, Basic)'
chk run1.log 'zb_lib: .*: downloaded' 'description downloaded'
chk run1.log 'zigbee/a4c138000000beef/state (r) {.*"power"' 'MQTT state'
chk run1.log 'state (r) {.*"status":"on"' 'set status on -> state on'
chk run2.log 'loaded 1 devices' 'restart: device restored'
chk run2.log 'start (resume): ok' 'restart: network resumed'
chk run2.log 'zb_lib: .*: cache' 'restart: description from cache'
if grep -q 'zb_lib: GET' "$W/run2.log"; then echo "FAIL restart made HTTP requests"; fail=1; fi
echo "logs: $W"; exit $fail
