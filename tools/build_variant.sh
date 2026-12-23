#!/bin/bash
# Build one release variant in its own build dir:  tools/build_variant.sh esp32s3-8mb [idf.py arguments, default: build]
# Variants: esp32 | esp32s3  x  4mb | 8mb | 16mb, plus esp32s3-8mb-octal and esp32s3-16mb-octal (octal PSRAM, untested). Needs the ESP-IDF environment. XZG_RELEASE_BASE=http://... = test server.
set -e
V=$1; shift || true
[[ $V =~ ^(esp32|esp32s3)-(4|8|16)mb(-octal)?$ ]] || { echo "usage: $0 <esp32|esp32s3>-<4|8|16>mb[-octal] [idf.py args]" >&2; exit 2; }
T=${BASH_REMATCH[1]} F=${BASH_REMATCH[2]} O=${BASH_REMATCH[3]}
[ -z "$O" ] || [ "$F" != 4 ] || { echo "no 4 MB octal variant" >&2; exit 2; }
DEFS="sdkconfig.defaults;sdkconfig.flash$F"; FILES="sdkconfig.defaults sdkconfig.defaults.$T sdkconfig.flash$F"
[ -z "$O" ] || { [ $T = esp32s3 ] || { echo "octal is S3 only" >&2; exit 2; }; DEFS="$DEFS;sdkconfig.defaults.s3octal"; FILES="$FILES sdkconfig.defaults.s3octal"; }
cd "$(dirname "$0")/.."
B=${BUILD_DIR:-build-$V}
for f in $FILES; do   # a stale sdkconfig ignores changed defaults
    if [ "$f" -nt "$B/sdkconfig" ]; then rm -f "$B/sdkconfig"; fi
done
[ $# -gt 0 ] || set -- build
exec idf.py -B "$B" -D IDF_TARGET=$T -D SDKCONFIG="$B/sdkconfig" -D SDKCONFIG_DEFAULTS="$DEFS" \
    ${XZG_RELEASE_BASE:+-D XZG_RELEASE_BASE="$XZG_RELEASE_BASE"} "$@"
