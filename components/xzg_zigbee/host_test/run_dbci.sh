#!/bin/sh
# Host test of the library CI build (tools/zigbee/dbci.py, check_handlers.py): determinism,
# new/changed/removed detection, schema regression -> exit 1.
# HOMED_SRC = homed-service-zigbee clone (default ~/scratch/homed-zigbee-src), HOMED_COMMON = homed-common.
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
T="$DIR/../../../tools/zigbee"
[ -d "$T" ] || { echo "SKIP (needs the XZG monorepo tools/zigbee)"; exit 0; }
UP=${HOMED_SRC:-$HOME/scratch/homed-zigbee-src}
CM=${HOMED_COMMON:-$HOME/scratch/homed-common}
if [ ! -f "$UP/deploy/data/usr/share/homed-zigbee/lumi.json" ] && [ -z "$(ls "$UP"/deploy/data/usr/share/homed-zigbee/*.json 2>/dev/null)" ]; then
  echo "dbci: SKIP (no homed-service-zigbee at $UP)"; exit 0
fi
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
run() { python3 "$T/dbci.py" --upstream "$UP" --common "$CM" "$@" > "$W/log" 2>&1; }
run --out "$W/a" --prev "$W/none"
run --out "$W/b" --prev "$W/none"
diff -r "$W/a" "$W/b" > /dev/null || { echo "dbci: FAIL not deterministic"; exit 1; }
# previous build: one description removed (-> new), one edited (-> changed), one extra (-> removed)
cp -R "$W/a" "$W/p"
set -- "$W"/p/v1/[0-9a-f]*.json; rm "$1"; printf ' ' >> "$2"; cp "$3" "$W/p/v1/00000000.json"
run --out "$W/c" --prev "$W/p"
grep -q ", 1 new / 1 changed / 1 removed," "$W/log" || { echo "dbci: FAIL diff"; cat "$W/log"; exit 1; }
grep -q "^## New models" "$W/c/report.md" && grep -q "^## Handler coverage" "$W/c/report.md"
# schema regression: previous index with another schema -> exit 1
sed 's/"schema":1/"schema":2/' "$W/a/v1/index.json" > "$W/x" && mv "$W/x" "$W/p/v1/index.json"
if run --out "$W/d" --prev "$W/p"; then echo "dbci: FAIL schema change not detected"; exit 1; fi
grep -q "REGRESSION: schema changed" "$W/log"
# v2: previous root with another schema -> exit 1; current v2 consistent (checked by dbci) and small
cp "$W/a/v1/index.json" "$W/p/v1/index.json" 2>/dev/null || true
sed 's/"s":2/"s":3/' "$W/a/v2/index.json" > "$W/x" && cp -R "$W/a/v2" "$W/p/" 2>/dev/null; mv "$W/x" "$W/p/v2/index.json"
if run --out "$W/e" --prev "$W/p"; then echo "dbci: FAIL v2 schema change not detected"; exit 1; fi
grep -q "REGRESSION: v2 schema changed" "$W/log"
python3 -c "import json,sys; v=json.load(open(sys.argv[1]))['v2']; assert v['root'] < 8192 and v['m_max'] < 12288 and v['descriptions'] > 300, v" "$W/a/meta.json"
python3 "$T/check_handlers.py" --db "$W/a" --json "$W/cov.json" > /dev/null
python3 -c "import json,sys; r=json.load(open(sys.argv[1])); assert r['firmware']['p']>40 and r['firmware']['a']>10 and r['descriptions']>1000" "$W/cov.json"
echo "dbci: OK ($(python3 -c "import json;print(json.load(open('$W/a/meta.json'))['models'])") models, deterministic, diff + regression detection, v2 $(python3 -c "import json;v=json.load(open('$W/a/meta.json'))['v2'];print('root %d B, %d manufacturers, max %d B'%(v['root'],v['manufacturers'],v['m_max']))"))"
