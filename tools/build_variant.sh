#!/bin/bash
# Build one release variant in its own build dir:  tools/build_variant.sh esp32s3-8mb [idf.py arguments, default: build]
# Variants: esp32 | esp32s3  x  4mb | 8mb | 16mb. Needs the ESP-IDF environment. XZG_RELEASE_BASE=http://... = test server.
set -e
V=$1; shift || true
[[ $V =~ ^(esp32|esp32s3)-(4|8|16)mb$ ]] || { echo "usage: $0 <esp32|esp32s3>-<4|8|16>mb [idf.py args]" >&2; exit 2; }
T=${BASH_REMATCH[1]} F=${BASH_REMATCH[2]}
cd "$(dirname "$0")/.."
B=${BUILD_DIR:-build-$V}
for f in sdkconfig.defaults sdkconfig.defaults.$T sdkconfig.flash$F; do   # a stale sdkconfig ignores changed defaults
    if [ "$f" -nt "$B/sdkconfig" ]; then rm -f "$B/sdkconfig"; fi
done
[ $# -gt 0 ] || set -- build
exec idf.py -B "$B" -D IDF_TARGET=$T -D SDKCONFIG="$B/sdkconfig" -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.flash$F" \
    ${XZG_RELEASE_BASE:+-D XZG_RELEASE_BASE="$XZG_RELEASE_BASE"} "$@"
