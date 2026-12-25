#!/bin/sh
# Host test of POST /restore: compiles main/backup.c itself against a fake NVS and HTTP request.
# Run: tools/test/restore_test.sh [dir with cJSON.c]   (default: managed_components, filled by the first idf.py build)
set -eu
CJ=${1:-managed_components/espressif__cjson/cJSON}
case $CJ in /*) ;; *) CJ=$(cd "$(dirname "$0")/../.." && pwd)/$CJ ;; esac
cd "$(dirname "$0")/../.."
[ -f "$CJ/cJSON.c" ] || { echo "no cJSON.c in $CJ"; exit 2; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
: > "$T/nvs.h"   # the NVS calls are faked in restore_test.c
cc -std=gnu11 -Wall -Wextra -Wno-deprecated-declarations -g -fsanitize=address,undefined -fno-sanitize-recover=all -I "$T" -I main -I "$CJ" \
   -o "$T/t" tools/test/restore_test.c main/const/keys.c "$CJ/cJSON.c"
"$T/t"
