// Host test: manifest parsing, app URL derivation, URL policy, image header checks, state machine.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "manifest.h"
#include "bridge_sm.h"

#define SHA "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void t_manifest(void)
{
    struct br_manifest m;
    const char *ok = "{\"schema\":1,\"chip\":\"esp32\",\"ts\":1764900000,\"version\":\"20261205 (abc)\",\"tag\":\"v20261205-abc1234\","
                     "\"app\":{\"file\":\"XZG_esp-idf.bin\",\"size\":1449000,\"sha256\":\"" SHA "\"},"
                     "\"fs\":{\"rev\":\"x\",\"file\":\"littlefs.bin\",\"size\":720896,\"sha256\":\"" SHA "\"}}";
    CHECK(br_manifest_parse(ok, &m) == NULL);
    CHECK(m.app_size == 1449000 && m.ts == 1764900000 && m.app_sha[0] == 0x00 && m.app_sha[31] == 0xFF && m.app_sha[9] == 0x99);
    CHECK(!strcmp(m.project, "XZG_esp-idf") && !strcmp(m.tag, "v20261205-abc1234"));
    CHECK(br_manifest_parse("nope", &m) != NULL);
    CHECK(br_manifest_parse("{\"schema\":2}", &m) != NULL);
    char buf[700];
    strcpy(buf, ok); memcpy(strstr(buf, "esp32"), "esp3s", 5);
    CHECK(br_manifest_parse(buf, &m) != NULL);                                   /* wrong chip */
    strcpy(buf, ok); memcpy(strstr(buf, "1449000"), "1638401", 7);
    CHECK(br_manifest_parse(buf, &m) != NULL);                                   /* > 0x190000 */
    strcpy(buf, ok); memcpy(strstr(buf, "1449000"), "1638400", 7);
    CHECK(br_manifest_parse(buf, &m) == NULL);                                   /* == 0x190000 */
    strcpy(buf, ok); buf[strstr(buf, SHA) - buf + 5] = 'g';
    CHECK(br_manifest_parse(buf, &m) != NULL);                                   /* bad hex */
    strcpy(buf, ok); memcpy(strstr(buf, "XZG_esp-idf.bin"), "../esp-idf.bin", 14);
    CHECK(br_manifest_parse(buf, &m) != NULL);                                   /* path in file */
    strcpy(buf, ok); memcpy(strstr(buf, "v20261205-abc1234"), "v2/../x", 7);
    CHECK(br_manifest_parse(buf, &m) != NULL);                                   /* path in tag */
}

static void t_url(void)
{
    struct br_manifest m = {0};
    strcpy(m.tag, "v1-abc"); strcpy(m.app_file, "XZG_esp-idf.bin");
    char o[256];
    CHECK(br_app_url("https://github.com/xyzroe/XZG_esp-idf/releases/latest/download/manifest.json", &m, o, sizeof o) == 0);
    CHECK(!strcmp(o, "https://github.com/xyzroe/XZG_esp-idf/releases/download/v1-abc/XZG_esp-idf.bin"));
    CHECK(br_app_url("http://192.168.1.5:8080/manifest.json", &m, o, sizeof o) == 0);
    CHECK(!strcmp(o, "http://192.168.1.5:8080/XZG_esp-idf.bin"));
    CHECK(br_app_url("http://h/a/manifest.json", &m, o, 10) != 0);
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
    /* STAGE failures: retried, then failed; app0 bridge (legacy overwritten) -> idle, app1 bridge -> legacy */
    br_sm_init(&s, 0); s.st = BR_STAGE; s.legacy_ok = 0;
    for (int i = 0; i < BR_FETCH_TRIES - 1; i++) CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_STAGE);
    CHECK(br_sm_step(&s, BR_EV_FAIL) == BR_FAILED && br_sm_action(&s) == BR_ACT_IDLE);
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
    CHECK(br_sm_action(&s) == BR_ACT_BOOT_LEGACY && !strcmp(br_sm_name(BR_COUNTDOWN), "countdown") && !strncmp(br_sm_name(BR_STAGE), "stage", 5));
}

int main(void)
{
    t_manifest(); t_url(); t_image(); t_sm();
    printf(fails ? "test_manifest: %d FAILED\n" : "test_manifest: all ok%.0d\n", fails);
    return fails != 0;
}
