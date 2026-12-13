// Host check of library/libclient.c (v2 chain root -> manufacturer -> description) against a running
// libserver (LIB=http://127.0.0.1:8099) that serves a dbgen.py output:
//   build/test_libclient <cache dir> [warm]
// cold run (empty cache): every level is downloaded once; warm run (same cache dir, new process): root answers
// 304, manufacturer files and descriptions come from the cache -> exactly 1 request. make libclient
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zb_lib.h"
static int done_n; static esp_err_t last; static char text[80];
static void on_done(uint32_t h, esp_err_t r, const zb_desc_t *d, void *c)
{
    (void)h; (void)c;
    last = r;
    snprintf(text, sizeof(text), "%s", d ? d->text : "");
    done_n++;
}
static int wait1(void) { int n = done_n; for (int i = 0; i < 200 && done_n == n; i++) usleep(50000); return done_n > n; }
static int fail;
static void req(const char *m, const char *n, esp_err_t want)
{
    zb_lib_request(zb_lib_hash(m, n), m, n);
    if (!wait1() || last != want) { printf("FAIL %s/%s: %d (want %d)\n", m, n, last, want); fail++; }
    else printf("  %s/%s -> %s %s\n", m[0] ? m : "*", n, want == ESP_OK ? "ok" : "not found", text);
}
int main(int argc, char **argv)
{
    const char *url = getenv("LIB") ? getenv("LIB") : "http://127.0.0.1:8099";
    bool warm = argc > 2 && !strcmp(argv[2], "warm");
    zb_lib_cfg_t c = {.url = url, .root = argc > 1 ? argv[1] : "/tmp/zblibtest", .on_done = on_done};
    if (zb_lib_init(&c)) return 1;
    req("SONOFF", "S60ZBTPF", ESP_OK);              // exact: root + m/sonoff + d
    req("", "lumi.sensor_motion", ESP_OK);          // no manufacturerName: wildcard group (manufacturer "")
    req("LUMI", "lumi.sensor_motion", ESP_OK);      // LUMI is an alias: not in the root, falls back to the group
    req("_TZ3000_kqvb5akv", "TS0001", ESP_OK);      // Tuya: manufacturer with any model
    req("MindY", "Leleka AQ1", ESP_ERR_NOT_FOUND);  // not in the library
    req("nobody", "nothing-xyz", ESP_ERR_NOT_FOUND);
    zb_lib_stat_t st; zb_lib_status(&st);
    // cold: root, m/sonoff, d, m/"" (group), d, m/tuya, d (LUMI: group file and description cached already)
    unsigned want_max = warm ? 1 : 7;
    if (st.reqs > want_max || st.schema != ZB_LIB_SCHEMA2) { printf("FAIL reqs %lu (max %u) schema %d\n", (unsigned long)st.reqs, want_max, st.schema); fail++; }
    printf("%s: reqs %lu cached %u neg %u -> %s\n", warm ? "warm" : "cold", (unsigned long)st.reqs, st.cached, st.neg, fail ? "FAIL" : "ok");
    return fail;
}
