#!/bin/sh
# Host test of saveJsonToNvs (main/config.c): write errors are returned and the blob is read back (length + CRC).
# The function is cut out of config.c between the SAVE_FAIL_START/END markers and built against a fake NVS.
# Run: tools/test/settings_save_test.sh [dir with cJSON.c]
set -eu
CJ=$("$(dirname "$0")/fetch_deps.sh" cjson "${1:-}") || exit 2
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
sed -n '/SAVE_FAIL_START/,/SAVE_FAIL_END/p' main/config.c > "$T/save.inc"
[ "$(wc -l < "$T/save.inc")" -gt 10 ]
cc -std=gnu11 -Wall -Wextra -Wno-deprecated-declarations -g -fsanitize=address,undefined -fno-sanitize-recover=all \
   -I "$T" -I "$CJ" -o "$T/t" tools/test/settings_save_test.c "$CJ/cJSON.c"
"$T/t"
