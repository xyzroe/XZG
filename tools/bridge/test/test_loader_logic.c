// decisions, token, URLs and manifest schema 2 of the loader
#include "loader_logic.h"
#include "loader_manifest.h"
#include "../../../main/xzg_cores.h"
#include <assert.h>

static enum ldr_do D(struct ldr_in i) { return ldr_decide(&i); }

int main(void)
{
    /* no command */
    assert(D((struct ldr_in){0}) == LDR_DO_BOOT);
    assert(D((struct ldr_in){.crash = true, .has_last = true}) == LDR_DO_BOOT);
    /* new app reset in its first seconds without a crash: twice back to it; after a crash or then: last good, once */
    assert(D((struct ldr_in){.aborted = true, .abrt = 0, .has_last = true}) == LDR_DO_BOOT_ABORTED);
    assert(D((struct ldr_in){.aborted = true, .abrt = 1}) == LDR_DO_BOOT_ABORTED);
    assert(D((struct ldr_in){.aborted = true, .abrt = 2, .has_last = true}) == LDR_DO_LAST);
    assert(D((struct ldr_in){.aborted = true, .crash = true, .has_last = true}) == LDR_DO_LAST);
    assert(D((struct ldr_in){.aborted = true, .crash = true, .has_last = true, .autodone = 1}) == LDR_DO_PAGE);
    assert(D((struct ldr_in){.aborted = true, .crash = true, .has_last = true, .last_same = true}) == LDR_DO_PAGE);
    assert(D((struct ldr_in){.aborted = true, .crash = true}) == LDR_DO_PAGE);
    /* commands */
    for (int op = 1; op < 256; op++) {
        enum ldr_do d = D((struct ldr_in){.op = op, .ver = 2, .has_last = true});
        assert(d == (op == 1 || op == 3 || op == 6 ? LDR_DO_CMD : op == 2 || op == 4 ? LDR_DO_WAIT : op == 7 ? LDR_DO_LAST : LDR_DO_REJECT));
        assert(D((struct ldr_in){.op = op, .ver = LDR_PROTO + 1}) == LDR_DO_REJECT && D((struct ldr_in){.op = op}) == LDR_DO_REJECT);
        assert(D((struct ldr_in){.op = op, .ver = 2, .crashes = 3}) == LDR_DO_PAGE);   /* a command that crashes the loader */
    }
    assert(D((struct ldr_in){.op = 1, .ver = 1, .aborted = true, .crash = true}) == LDR_DO_CMD);
    assert(D((struct ldr_in){.op = 7, .ver = 2}) == LDR_DO_PAGE);
    assert(D((struct ldr_in){.op = 7, .ver = 2, .has_last = true, .last_same = true}) == LDR_DO_PAGE);
    /* one-shot: a command taken by an earlier start is over when app and web FS are complete, else it goes on */
    for (int op = 1; op <= 7; op++) {
        struct ldr_in i = {.op = op, .ver = 2, .intact = true, .has_last = true};
        enum ldr_do first = D(i);
        assert(first != LDR_DO_DROP);                      /* explicit request, first start */
        i.running = true;
        assert(D(i) == (op <= 4 ? LDR_DO_DROP : first));   /* 6: app0 may be the bridge, 7: crash loop */
        i.intact = false;
        assert(D(i) == first);                             /* upload or download cut half way */
        i.replaced = true;                                 /* another app was flashed: always void, also after a crash loop */
        assert(D(i) == LDR_DO_DROP);
        i.running = false;
        assert(D(i) == LDR_DO_DROP);
        i.ver = LDR_PROTO + 1;
        assert(D(i) == LDR_DO_REJECT);
    }
    assert(ldr_parts(1) == 1 && ldr_parts(3) == 2 && ldr_parts(6) == 3 && !ldr_parts(2) && !ldr_parts(7));

    /* page after a crash loop: a build without a release is named, never installed by itself */
    assert(strstr(ldr_crash_text(false, false), "no good build") && strstr(ldr_crash_text(true, false), "upload the last good build again"));
    assert(strstr(ldr_crash_text(true, true), "it is the last good build itself") && ldr_crash_text(false, true) == ldr_crash_text(false, false));
    for (int k = 0; k < 4; k++) assert(strlen(ldr_crash_text(k & 1, k & 2)) < LDR_MSG_MAX);

    /* every source gets its turn, a missing one is never chosen */
    for (int f = 0; f < 3; f++)
        for (int has = 0; has < 2; has++) {
            int seen = 0;
            assert((int)ldr_next_src(f, -1, has) == f);
            for (int k = 0; k < 12; k++) seen |= 1 << ldr_next_src(f, k, has);
            assert(seen == (f == LDR_SRC_MANIFEST ? 4 : f == LDR_SRC_LAST ? 6 : has ? 7 : 5));
        }
    assert(ldr_backoff_s(0) == 5 && ldr_backoff_s(100) == 600);

    /* token */
    const char *t = "0123456789abcdef0123456789abcdef";
    assert(ldr_token_valid(t) && !ldr_token_valid(t + 1) && !ldr_token_valid("0123456789ABCDEF0123456789abcdef") && !ldr_token_valid("") && !ldr_token_valid("0123456789abcdef0123456789abcdef0"));
    assert(ldr_token_ok("", NULL) && ldr_token_ok(t, t) && !ldr_token_ok(t, NULL) && !ldr_token_ok(t, "") && !ldr_token_ok(t, "0123456789abcdef0123456789abcdee"));
    assert(!ldr_token_ok("-", "-") && !ldr_token_ok("-", ""));   /* damaged token in NVS */

    /* URLs */
    char u[96];
    assert(!ldr_manifest_url("http://h:1/download/nightly/XZG_app.bin", u, sizeof u) && !strcmp(u, "http://h:1/download/nightly/manifest.json"));
    assert(ldr_manifest_url("http://host", u, sizeof u) && ldr_manifest_url("x", u, sizeof u) && ldr_manifest_url("http://h/a/b", u, 10));
    assert(!ldr_file_url("https://g/r/releases/latest/download/manifest.json", "20261223", "a.bin", u, sizeof u) && !strcmp(u, "https://g/r/releases/download/20261223/a.bin"));
    assert(!ldr_file_url("https://g/r/releases/download/nightly/manifest.json", "nightly", "a.bin", u, sizeof u) && !strcmp(u, "https://g/r/releases/download/nightly/a.bin"));
    assert(ldr_file_url("https://g/r/releases/download/nightly/manifest.json", "nightly", "a.bin", u, 20));
    assert(ldr_layout(0x220000)->flash_mb == 4 && ldr_layout(0x9A0000)->flash_mb == 16 && !ldr_layout(0x190000));

    /* superblock order */
    uint8_t a[16] = {5}, b[16] = {6};
    memcpy(a + 8, "littlefs", 8);
    assert(ldr_fs_magic(a, b) && !ldr_fs_newer(a, b) && !ldr_fs_magic(b, b));
    memcpy(b + 8, "littlefs", 8);
    assert(ldr_fs_newer(a, b) && !ldr_fs_newer(b, a) && !ldr_fs_newer(a, a));
    memset(a, 0xFF, 4); assert(ldr_fs_newer(a, b));   /* wrap */

    /* manifest */
#define H64 "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define FI(n, s) "{\"file\":\"" n "\",\"size\":" s ",\"sha256\":\"" H64 "\"}"
#define M(schema, tag, app, fs) "{\"schema\":" schema ",\"tag\":\"" tag "\",\"variants\":{\"esp32-4mb\":{\"app\":" app ",\"fs\":" fs "}}}"
    struct ldr_release r;
    assert(!ldr_manifest_parse(M("2", "nightly", FI("a.bin", "1700000"), FI("f.bin", "720896")), "esp32-4mb", &r));
    assert(r.app.size == 1700000 && r.fs.size == 720896 && r.app.sha[1] == 0x11 && !strcmp(r.tag, "nightly") && !strcmp(r.fs.file, "f.bin"));
    assert(!strcmp(ldr_manifest_parse(M("2", "n", FI("a.bin", "1700000"), FI("f.bin", "720896")), "esp32s3-4mb", &r), "manifest: variant missing"));
    assert(ldr_manifest_parse(M("1", "n", FI("a.bin", "1700000"), FI("f.bin", "720896")), "esp32-4mb", &r));
    assert(ldr_manifest_parse(M("2", "../x", FI("a.bin", "1700000"), FI("f.bin", "720896")), "esp32-4mb", &r));
    assert(ldr_manifest_parse(M("2", "n", FI("a/b.bin", "1700000"), FI("f.bin", "720896")), "esp32-4mb", &r));
    assert(ldr_manifest_parse(M("2", "n", FI("a.bin", "17000000000"), FI("f.bin", "720896")), "esp32-4mb", &r));
    assert(ldr_manifest_parse(M("2", "n", FI("a.bin", "1700000"), "{}"), "esp32-4mb", &r));
    assert(ldr_manifest_parse(NULL, "esp32-4mb", &r) && ldr_manifest_parse("<html>", "esp32-4mb", &r) && ldr_manifest_parse("[]", "x", &r));
    /* variant of the chip: a release without it installs nothing */
    assert(!strcmp(ldr_manifest_parse(M("2", "n", FI("a.bin", "1700000"), FI("f.bin", "720896")), "esp32-4mb-solo", &r), "manifest: variant missing"));
#define MS "{\"schema\":2,\"tag\":\"n\",\"variants\":{\"esp32-4mb\":{\"app\":" FI("dual.bin", "1700000") ",\"fs\":" FI("f.bin", "720896") "},\"esp32-4mb-solo\":{\"app\":" FI("solo.bin", "1700000") ",\"fs\":" FI("f.bin", "720896") "}}}"
    for (int cores = 1; cores <= 2; cores++) {
        char v[24];
        snprintf(v, sizeof v, "%s-%umb%s", "esp32", 4, xzg_cores_suffix(cores));
        assert(!ldr_manifest_parse(MS, v, &r) && !strcmp(r.app.file, cores == 1 ? "solo.bin" : "dual.bin"));
    }
    printf("test_loader_logic: OK\n");
    return 0;
}
