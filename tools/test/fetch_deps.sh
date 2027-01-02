#!/bin/sh
# Host-test dependencies that a fresh checkout does not have (no managed_components before the first build, no sibling repos).
#   tools/test/fetch_deps.sh cjson       prints the dir with cJSON.c
#   tools/test/fetch_deps.sh automation  prints the path of xzg_automation_component/schema/example.json
# First choice: managed_components (or $2 / $XZG_CJSON_DIR for cJSON), then the sibling checkout, then a shallow clone into
# $XZG_TEST_DEPS (default ~/.cache/xzg-test). Versions: cJSON v1.7.19 (same as the CI "Fetch cJSON" step), the automation
# component at the tag pinned in main/idf_component.yml (no second copy of the version). Failure: exit 2, "cannot fetch X".
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CACHE=${XZG_TEST_DEPS:-$HOME/.cache/xzg-test}
clone() { # <url> <tag> <dir>
    [ -d "$3/.git" ] && return 0
    mkdir -p "$(dirname "$3")"
    rm -rf "$3.tmp"
    git clone -q --depth 1 --branch "$2" "$1" "$3.tmp" 2>/dev/null || { rm -rf "$3.tmp"; echo "cannot fetch $1 ($2): no network or no cache in $CACHE" >&2; exit 2; }
    mv "$3.tmp" "$3"
}
case ${1:-} in
cjson)
    for d in "${2:-}" "${XZG_CJSON_DIR:-}" "$ROOT/managed_components/espressif__cjson/cJSON"; do
        [ -n "$d" ] && [ -f "$d/cJSON.c" ] && { (cd "$d" && pwd); exit 0; }
    done
    clone https://github.com/DaveGamble/cJSON.git v1.7.19 "$CACHE/cJSON-v1.7.19"
    echo "$CACHE/cJSON-v1.7.19" ;;
automation)
    for f in "${AU_EXAMPLE:-}" "$ROOT/managed_components/xyzroe__xzg_automation_component/schema/example.json" "$ROOT/../xzg_automation_component/schema/example.json"; do
        [ -n "$f" ] && [ -f "$f" ] && { echo "$f"; exit 0; }
    done
    V=$(awk '/xyzroe\/xzg_automation_component:/{f=1} f&&/version:/{gsub(/"/,"",$2); print $2; exit}' "$ROOT/main/idf_component.yml")
    [ -n "$V" ] || { echo "cannot read the xzg_automation_component pin from main/idf_component.yml" >&2; exit 2; }
    clone https://github.com/xyzroe/xzg_automation_component.git "$V" "$CACHE/xzg_automation_component-$V"
    echo "$CACHE/xzg_automation_component-$V/schema/example.json" ;;
*) echo "usage: $0 cjson [dir] | automation" >&2; exit 2 ;;
esac
