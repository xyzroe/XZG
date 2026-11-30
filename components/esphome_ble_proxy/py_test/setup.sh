#!/bin/sh
# Creates venv ~/xzg_development/blproxy-venv and installs test deps.
set -e
V="$HOME/xzg_development/blproxy-venv"
PY=""
for c in "$(which python3)" /opt/local/bin/python3.14 /opt/local/bin/python3.13 /opt/local/bin/python3.12 /opt/local/bin/python3.11 "$HOME/esp/pybin/python3"; do
  [ -x "$c" ] || continue
  if "$c" -c 'import sys;sys.exit(sys.version_info<(3,11))' 2>/dev/null; then PY="$c"; break; fi
done
[ -n "$PY" ] || { echo "no python >= 3.11 found"; exit 1; }
echo "using $PY"
[ -d "$V" ] || "$PY" -m venv "$V"
"$V/bin/pip" install -U pip
D="$(cd "$(dirname "$0")" && pwd)"
"$V/bin/pip" install aioesphomeapi
for p in habluetooth bleak bleak-esphome; do "$V/bin/pip" install "$p" || echo "WARN: $p not installed"; done
"$V/bin/pip" freeze | grep -iE 'aioesphomeapi|habluetooth|bleak|protobuf'
