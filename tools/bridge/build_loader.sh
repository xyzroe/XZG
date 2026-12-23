#!/bin/bash
# Build the loader:  tools/bridge/build_loader.sh <esp32|esp32s3> [idf.py arguments, default: build]
# Result: tools/bridge/build-loader-<chip>/xzg_loader.bin (BUILD_DIR overrides), one binary for all flash sizes, goes to the
# partition `loader`. Needs the ESP-IDF environment. XZG_RELEASE_BASE=http://... = test server. One chip at a time: both
# share managed_components.
set -e
T=$1; shift || true
[[ $T =~ ^esp32(s3)?$ ]] || { echo "usage: $0 <esp32|esp32s3> [idf.py args]" >&2; exit 2; }
cd "$(dirname "$0")"
B=${BUILD_DIR:-build-loader-$T}
for f in sdkconfig.defaults sdkconfig.real.defaults sdkconfig.loader.defaults*; do   # a stale sdkconfig ignores changed defaults
    if [ "$f" -nt "$B/sdkconfig" ]; then rm -f "$B/sdkconfig"; fi
done
[ $# -gt 0 ] || set -- build
exec idf.py -B "$B" -D IDF_TARGET=$T -D XZG_PROFILE=loader -D SDKCONFIG="$B/sdkconfig" \
    ${XZG_RELEASE_BASE:+-D XZG_RELEASE_BASE="$XZG_RELEASE_BASE"} "$@"
