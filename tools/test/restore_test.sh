#!/bin/sh
# Host test of GET /backup + POST /restore: main/backup.c against a fake NVS and HTTP request, with every group of the
# table in main/settings.c (a new row is tested without a change here).
# Run: tools/test/restore_test.sh [dir with cJSON.c]   (default: managed_components, else fetched by fetch_deps.sh)
set -eu
CJ=$("$(dirname "$0")/fetch_deps.sh" cjson "${1:-}") || exit 2
cd "$(dirname "$0")/../.."
# a group saved past the table would be missing in the backup (hw-cand in board.c is no setting)
# allow-list: radio_ops.c iek_save writes the "ie1..ie3" blobs (namespace "radioops", `&s_iek`): a per-chip safety copy of the radio
# IEEE/install key, bound to the physical chip, not a portable setting; a backup restored on another board must not write a foreign IEEE.
if grep -nE '(saveJsonToNvs|nvs_set_blob)\(' main/*.c | grep -vE '^main/(settings|config|backup|ldr_handoff)\.c:|^main/board\.c:.*candKey|^main/radio_ops\.c:[0-9]+:.*nvs_set_blob\(h, k, &s_iek'; then
    echo "settings are saved outside of the table in main/settings.c"; exit 1
fi
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
sed -nE 's/.*X\([A-Z][A-Za-z]*, ("[^"]+"),.*, ([a-zA-Z_]+)\).*/{\1, \2},/p' main/settings.c > "$T/groups.inc"
[ "$(wc -l < "$T/groups.inc")" -eq "$(grep -cE ' X\([A-Z][A-Za-z]*, "' main/settings.c)" ] && [ -s "$T/groups.inc" ]
awk '/^#define MAX_RULES/{p=1} /^#define (MAX_SESSIONS|COOKIE)/{next} /^static char s_sess/{next} /^static int s_sess/{next} /^static ws_lim_t s_lim/{next} /memset\(s_sess/{next}
     /^\/\/ Native IPv6 peers/{p=0} /^const char \*access_restore_check/{p=1} p{print} p&&done&&/^}/{exit}
     /^const char \*access_restore_check/{done=1}' main/access.c > "$T/access.inc"
{ sed -n '/^enum { BLE_ROLE_OFF/p; /^typedef struct/,/^} BleConfigStruct;/p' main/ble_glue.h
  sed -n '/^void ble_cfg_to_json/,/^extern SystemConfigStruct/{/^extern/d;p;}' main/ble_glue.c; } > "$T/ble.inc"
: > "$T/nvs.h"   # the NVS calls are faked in restore_test.c
printf 'typedef int esp_err_t;\n#define ESP_ERR_NO_MEM 0x101\n' > "$T/esp_err.h"
cat > "$T/esp_http_server.h" <<'EOF'
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1 };
typedef struct { size_t content_len; const char *body; size_t pos; uint32_t ip; } httpd_req_t;
typedef void *httpd_handle_t;
typedef struct { const char *uri; int method; esp_err_t (*handler)(httpd_req_t *); } httpd_uri_t;
EOF
cc -std=gnu11 -Wall -Wextra -Wno-deprecated-declarations -Wno-unused-function -g -fsanitize=address,undefined -fno-sanitize-recover=all \
   -I "$T" -I main -I "$CJ" -o "$T/t" tools/test/restore_test.c main/const/keys.c "$CJ/cJSON.c"
"$T/t"
