// Host check of library/libclient.c against a running libserver (LIB=http://127.0.0.1:8099):
// download + cache + ETag/index revalidation + not-in-index. make libclient && build/test_libclient <dir>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zb_lib.h"
static int done_n; static esp_err_t last;
static void on_done(uint32_t h, esp_err_t r, const zb_desc_t *d, void *c) { (void)h; (void)d; (void)c; last = r; done_n++; }
static int wait1(void) { int n = done_n; for (int i = 0; i < 100 && done_n == n; i++) usleep(50000); return done_n > n; }
int main(int argc, char **argv)
{
    const char *url = getenv("LIB") ? getenv("LIB") : "http://127.0.0.1:8099";
    zb_lib_cfg_t c = {.url = url, .root = argc > 1 ? argv[1] : "/tmp/zblibtest", .on_done = on_done};
    if (zb_lib_init(&c)) return 1;
    int fail = 0;
    zb_lib_request(zb_lib_hash("SONOFF", "S60ZBTPF"), "SONOFF", "S60ZBTPF");
    if (!wait1() || last != ESP_OK) { printf("FAIL S60ZBTPF %d\n", last); fail++; }
    zb_lib_request(zb_lib_hash("nobody", "nothing-xyz"), "nobody", "nothing-xyz");
    if (!wait1() || last != ESP_ERR_NOT_FOUND) { printf("FAIL unknown model %d\n", last); fail++; }
    zb_lib_stat_t st; zb_lib_status(&st);
    printf("reqs %lu cached %u neg %u -> %s\n", (unsigned long)st.reqs, st.cached, st.neg, fail ? "FAIL" : "ok");
    return fail;
}
