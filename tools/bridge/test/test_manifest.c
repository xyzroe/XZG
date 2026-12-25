// Host test: manifest parsing, app URL derivation, URL policy, image header checks, state machine.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "manifest.h"
#include "bridge_sm.h"
#include "loader_logic.h"

#define SHA "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *E(char *b, const char *file, unsigned size) { snprintf(b, 200, "{\"file\":\"%s\",\"size\":%u,\"sha256\":\"" SHA "\"}", file, size); return b; }
static char man[3000];
/* manifest with one value replaced */
static const char *mk(int schema, const char *tag, unsigned proto, unsigned ldr, unsigned certs, const char *var, unsigned app, unsigned fs, const char *file)
{
    char a[200], f[200], l[200], c[200];
    E(l, file, ldr); l[strlen(l) - 1] = 0;
    snprintf(man, sizeof man, "{\"schema\":%d,\"version\":\"20261224 (abc1234)\",\"tag\":\"%s\",\"variants\":{\"%s\":{\"app\":%s,\"fs\":%s}},"
            "\"loaders\":{\"esp32\":%s,\"proto\":%u,\"version\":\"x\"}},\"certs\":%s}", schema, tag, var, E(a, "xzg-app.bin", app), E(f, "xzg-fs.bin", fs), l, proto, E(c, "xzg-certs.bin", certs));
    return man;
}
static void t_manifest(void)
{
    struct br_release r;
    for (int i = 0; i < 3; i++) {
        const xzg_layout_t *l = &XZG_LAYOUTS[i];
        char v[16];
        snprintf(v, sizeof v, "esp32-%dmb", l->flash_mb);
        CHECK(!br_release_parse(mk(2, "nightly", 2, 680000, 16384, v, 1727216, l->webfs_size, "xzg-loader-esp32-nightly.bin"), l, false, &r));
        CHECK(r.loader.size == 680000 && r.certs.size == 16384 && r.app.size == 1727216 && r.fs.size == l->webfs_size && !strcmp(r.tag, "nightly"));
        CHECK(r.loader.sha[0] == 0 && r.loader.sha[31] == 0xFF && r.app.sha[9] == 0x99 && !strcmp(r.loader.file, "xzg-loader-esp32-nightly.bin") && !strcmp(r.fs.file, "xzg-fs.bin"));
        CHECK(!br_release_parse(mk(2, "1", 3, XZG_LOADER_SIZE, 16384, v, l->app_size, l->webfs_size, "l.bin"), l, false, &r));   /* limits */
        CHECK(br_release_parse(mk(1, "1", 2, 680000, 16384, v, 1727216, l->webfs_size, "l.bin"), l, false, &r));                 /* schema */
        CHECK(br_release_parse(mk(2, "a/../b", 2, 680000, 16384, v, 1727216, l->webfs_size, "l.bin"), l, false, &r));
        CHECK(br_release_parse(mk(2, "1", 1, 680000, 16384, v, 1727216, l->webfs_size, "l.bin"), l, false, &r));                 /* loader without op 6 */
        CHECK(br_release_parse(mk(2, "1", 2, XZG_LOADER_SIZE + 1, 16384, v, 1727216, l->webfs_size, "l.bin"), l, false, &r));
        CHECK(br_release_parse(mk(2, "1", 2, 680000, 8192, v, 1727216, l->webfs_size, "l.bin"), l, false, &r));
        CHECK(br_release_parse(mk(2, "1", 2, 680000, 16384, "esp32s3-8mb", 1727216, l->webfs_size, "l.bin"), l, false, &r));     /* other variant only */
        CHECK(br_release_parse(mk(2, "1", 2, 680000, 16384, v, l->app_size + 1, l->webfs_size, "l.bin"), l, false, &r));
        CHECK(br_release_parse(mk(2, "1", 2, 680000, 16384, v, 1727216, l->webfs_size - 4096, "l.bin"), l, false, &r));          /* web FS of another size */
        CHECK(br_release_parse(mk(2, "1", 2, 680000, 16384, v, 1727216, l->webfs_size, "../l.bin"), l, false, &r));
        mk(2, "1", 2, 680000, 16384, v, 1727216, l->webfs_size, "l.bin");
        *strstr(man, "0011") = 'g'; CHECK(br_release_parse(man, l, false, &r));
    }
    CHECK(br_release_parse("nope", &XZG_LAYOUTS[0], false, &r) && br_release_parse(NULL, &XZG_LAYOUTS[0], false, &r) && br_release_parse("{\"schema\":2}", &XZG_LAYOUTS[0], false, &r));
}

/* a dual-core board never gets the -solo files, a single-core one nothing else, whatever the release contains */
static void t_cores(void)
{
    struct br_release r;
    char both[4000], a[200], b[200], f[200], l[200], c[200];
    for (int have = 0; have < 4; have++) for (int cores = 0; cores < 3; cores++) for (int i = 0; i < 3; i++) for (int solo = 0; solo < 2; solo++) {
        const xzg_layout_t *y = &XZG_LAYOUTS[i];
        char lc[20] = "";
        E(l, "l.bin", 680000); l[strlen(l) - 1] = 0;
        if (cores) snprintf(lc, sizeof lc, ",\"cores\":%d", cores);
        E(f, "f.bin", XZG_LAYOUTS[0].webfs_size); E(a, "dual.bin", 1727216); E(b, "solo.bin", 1727216);
        int n = snprintf(both, sizeof both, "{\"schema\":2,\"version\":\"v\",\"tag\":\"t\",\"loaders\":{\"esp32\":%s,\"proto\":2%s}},\"certs\":%s,\"variants\":{\"x\":{}", l, lc, E(c, "c.bin", 16384));
        if (have & 1) n += snprintf(both + n, sizeof both - n, ",\"esp32-4mb\":{\"app\":%s,\"fs\":%s}", a, f);
        if (have & 2) n += snprintf(both + n, sizeof both - n, ",\"esp32-4mb-solo\":{\"app\":%s,\"fs\":%s}", b, f);
        snprintf(both + n, sizeof both - n, "}}");
        const char *e = br_release_parse(both, y, solo, &r);
        if (solo) { CHECK(!e == (!i && have & 2 && cores == 1)); CHECK(e ? !strcmp(e, BR_E_NO_SOLO) : r.solo && !strcmp(r.app.file, "solo.bin")); }
        else { CHECK(!e == (!i && have & 1)); CHECK(e || (!r.solo && !strcmp(r.app.file, "dual.bin"))); }
    }
}

static void t_url(void)
{
    char o[LDR_URL_MAX + 1];
    CHECK(!ldr_file_url("https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", "20261224", "a.bin", o, sizeof o));
    CHECK(!strcmp(o, "https://github.com/xyzroe/XZG/releases/download/20261224/a.bin"));
    CHECK(!ldr_file_url("http://192.168.1.5:8080/manifest.json", "20261224", "a.bin", o, sizeof o) && !strcmp(o, "http://192.168.1.5:8080/a.bin"));
    CHECK(br_url_allowed("https://github.com/x", 0) && !br_url_allowed("http://1.2.3.4/m", 0) && br_url_allowed("http://1.2.3.4/m", 1));
    CHECK(!br_url_allowed("ftp://x", 1) && !br_url_allowed("https://", 1));
}

static void t_image(void)
{
    uint8_t h[BR_HDR_NEED] = {0};
    h[0] = 0xE9; h[1] = 5; h[32] = 0x32; h[33] = 0x54; h[34] = 0xCD; h[35] = 0xAB;
    strcpy((char *)h + 80, "XZG_esp-idf");
    CHECK(br_image_check(h, sizeof h, "XZG_esp-idf") == NULL);
    CHECK(br_image_check(h, sizeof h - 1, "XZG_esp-idf") != NULL);
    CHECK(br_image_check(h, sizeof h, "xzg_bridge") != NULL);
    h[12] = 2; CHECK(br_image_check(h, sizeof h, "XZG_esp-idf") != NULL); h[12] = 0;   /* esp32s2 chip id */
    h[32] = 0; CHECK(br_image_check(h, sizeof h, "XZG_esp-idf") != NULL); h[32] = 0x32;
    h[0] = 0xEA; CHECK(br_image_check(h, sizeof h, "XZG_esp-idf") != NULL);
}

static void t_sm(void)
{
    struct br_sm s;
    br_sm_init(&s, 1);   /* dry run: full path ends in DRY_DONE, legacy boot */
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_IMPORT && br_sm_step(&s, BR_EV_OK) == BR_NET);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_NET && br_sm_step(&s, BR_EV_OK) == BR_CHECK);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_CHECK && br_sm_step(&s, BR_EV_OK) == BR_COUNTDOWN && s.fetch_fails == 0);
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_STAGE && br_sm_step(&s, BR_EV_CANCEL) == BR_STAGE);   /* point of no return: no cancel */
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_DRY_DONE && br_sm_action(&s) == BR_ACT_BOOT_LEGACY);
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_DRY_DONE);                             /* terminal is sticky */
    br_sm_init(&s, 0);   /* real: countdown -> stage -> finish; finisher failure -> failed */
    s.st = BR_COUNTDOWN;
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_STAGE && br_sm_step(&s, BR_EV_OK) == BR_FINISH && br_sm_step(&s, BR_EV_CANCEL) == BR_FINISH);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED);
    /* cancel in CHECK/COUNTDOWN: nothing was written, legacy intact -> boot legacy */
    br_sm_init(&s, 0); s.st = BR_COUNTDOWN;
    CHECK(br_sm_step(&s, BR_EV_CANCEL) == BR_CANCELLED && br_sm_action(&s) == BR_ACT_BOOT_LEGACY);
    br_sm_init(&s, 0); s.st = BR_CHECK;
    CHECK(br_sm_step(&s, BR_EV_CANCEL) == BR_CANCELLED && br_sm_action(&s) == BR_ACT_BOOT_LEGACY);
    /* STAGE failures: without the old firmware retried for ever, in a dry run given up */
    br_sm_init(&s, 0); s.st = BR_STAGE; s.legacy_ok = 0;
    for (int i = 0; i < 50; i++) CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_STAGE);   /* no way back: never gives up */
    br_sm_init(&s, 0); s.st = BR_CHECK; s.legacy_ok = 0; s.resumed = 1;
    for (int i = 0; i < 50; i++) CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_CHECK);
    br_sm_init(&s, 0); s.st = BR_STAGE;
    for (int i = 0; i < BR_FETCH_TRIES; i++) br_sm_step(&s, BR_EV_FAIL);
    CHECK(s.st == BR_FAILED && br_sm_action(&s) == BR_ACT_BOOT_LEGACY);
    br_sm_init(&s, 0); s.st = BR_CHECK;
    for (int i = 0; i < BR_FETCH_TRIES - 1; i++) CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_CHECK);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED && br_sm_action(&s) == BR_ACT_BOOT_LEGACY);
    br_sm_init(&s, 0);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED);                              /* precheck */
    br_sm_init(&s, 0); s.st = BR_IMPORT;
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED);
    /* app1 bridge: countdown -> self-copy (no cancel) -> stage; failure -> idle (legacy app0 gone) */
    br_sm_init(&s, 0); s.st = BR_COUNTDOWN; s.self_copy = 1;
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_SELFCOPY && br_sm_step(&s, BR_EV_CANCEL) == BR_SELFCOPY);
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_STAGE && !s.legacy_ok);
    br_sm_init(&s, 0); s.st = BR_SELFCOPY;
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED && br_sm_action(&s) == BR_ACT_IDLE);
    br_sm_init(&s, 1); s.st = BR_COUNTDOWN; s.self_copy = 1;   /* dry run never self-copies */
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_STAGE);
    /* resumed after the point of no return: CHECK ok -> STAGE directly (no countdown) */
    br_sm_init(&s, 0); s.st = BR_CHECK; s.resumed = 1; s.legacy_ok = 0;
    CHECK(br_sm_step(&s, BR_EV_OK) == BR_STAGE);
    br_sm_init(&s, 0); s.st = BR_IMPORT;
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED);
    CHECK(br_sm_action(&s) == BR_ACT_BOOT_LEGACY && !strcmp(br_sm_name(BR_COUNTDOWN), "countdown") && !strcmp(br_sm_name(BR_FINISH), "last step"));
}

int main(void)
{
    t_manifest(); t_cores(); t_url(); t_image(); t_sm();
    printf(fails ? "test_manifest: %d FAILED\n" : "test_manifest: all ok%.0d\n", fails);
    return fails != 0;
}
