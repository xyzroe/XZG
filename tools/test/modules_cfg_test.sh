#!/bin/sh
# Host test (#363 Modules): the automations engine switch in the "automationCfg" group (main/settings.c au_from/au_to).
# Old configs and backups without "on" keep the engine off; a saved value survives a backup round trip.
# Run: tools/test/modules_cfg_test.sh [dir with cJSON.c]   (default: managed_components, filled by the first idf.py build)
set -eu
CJ=${1:-managed_components/espressif__cjson/cJSON}
case $CJ in /*) ;; *) CJ=$(cd "$(dirname "$0")/../.." && pwd)/$CJ ;; esac
cd "$(dirname "$0")/../.."
[ -f "$CJ/cJSON.c" ] || { echo "no cJSON.c in $CJ"; exit 2; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
{ echo '#include <stdbool.h>'; echo '#include <stdint.h>'; echo '#include "cJSON.h"'
  echo 'typedef struct {'; sed -n '/bool on; .*engine switched on/,/^} AutomationConfigStruct;/p' main/settings.h
  sed -n '/^static void au_from/,/^}/p; /^static void au_to/,/^}/p' main/settings.c; } > "$T/au.inc"
grep -q 'au_to' "$T/au.inc" || { echo "au_from/au_to not found"; exit 1; }
cat > "$T/t.c" <<'EOC'
#include <stdio.h>
#include <string.h>
#include "au.inc"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static AutomationConfigStruct parse(const char *s)
{
    AutomationConfigStruct c; memset(&c, 0xAA, sizeof c);
    cJSON *o = cJSON_Parse(s); au_from(&c, o); cJSON_Delete(o); return c;
}
int main(void)
{
    AutomationConfigStruct c = parse("{}"); // factory / old backup without the group keys
    CHECK(!c.on && !c.safe && c.rate_n == 10 && c.rate_win == 10 && c.rate_off == 60 && c.cap == 20 && c.delay == 60);
    c = parse("{\"lat\":50.1,\"lon\":8.6}"); // pre-switch config: only coordinates
    CHECK(!c.on);
    c = parse("{\"on\":1}");  // not a bool: ignored
    CHECK(!c.on);
    c = parse("{\"on\":true,\"delay\":5}");
    CHECK(c.on && c.delay == 60);
    cJSON *o = cJSON_CreateObject(); au_to(&c, o); // backup round trip
    AutomationConfigStruct d; memset(&d, 0, sizeof d); au_from(&d, o);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(o, "on")) && d.on && d.delay == c.delay && d.cap == c.cap);
    cJSON_Delete(o);
    printf(fails ? "modules_cfg_test: %d FAILED\n" : "modules_cfg_test: OK\n", fails);
    return fails != 0;
}
EOC
cc -std=c11 -Wall -Werror -I"$CJ" -I"$T" -o "$T/t" "$T/t.c" "$CJ/cJSON.c" -lm
"$T/t"
