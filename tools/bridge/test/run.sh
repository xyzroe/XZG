#!/bin/sh
# Host unit test; no ESP headers. cJSON comes from the espressif/cjson managed component (IDF 6.x no longer ships it):
# CJSON_DIR=<dir with cJSON.c, e.g. .../espressif__cjson/cJSON>, else ../managed_components (after one `idf.py build`), else the repo-root managed_components.
set -e
cd "$(dirname "$0")"
CJ="${CJSON_DIR:-}"
if [ -z "$CJ" ]; then
  for d in ../managed_components/espressif__cjson ../../../managed_components/espressif__cjson; do
    [ -f "$d/cJSON/cJSON.c" ] && CJ="$d/cJSON" && break
  done
fi
[ -f "$CJ/cJSON.c" ] || { echo "cJSON.c not found; set CJSON_DIR or build once (idf.py build)"; exit 2; }
OUT="${TMPDIR:-/tmp}/bridge_test_import"
cc -std=c11 -w -g -c -I"$CJ" "$CJ/cJSON.c" -o "$OUT.cjson.o"   # third-party: no -Werror
cc -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I../main -I"$CJ" \
   test_import.c ../main/legacy_import.c "$OUT.cjson.o" -o "$OUT"
"$OUT"
