// Host unit test, needs cJSON (managed_components/espressif__cjson/cJSON after one build):
// CJ=managed_components/espressif__cjson/cJSON; cc -I main -I $CJ -o /tmp/fwum_test tools/test/fwupdate_manifest_test.c $CJ/cJSON.c && /tmp/fwum_test [manifest.json variant]
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include "fwupdate_manifest.h"

#define SHA "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define APP "\"app\":{\"file\":\"a.bin\",\"size\":1700000,\"sha256\":\"" SHA "\"}"
#define FS4 "\"fs\":{\"file\":\"f.bin\",\"size\":720896,\"sha256\":\"" SHA "\",\"rev\":\"abc1234\"}"
#define HEAD(schema) "{\"schema\":" schema ",\"version\":\"20261224 (abc1234)\",\"tag\":\"nightly\",\"ts\":1798000000,\"notes\":\"n\",\"url\":\"https://x\","
#define V4 "\"variants\":{\"esp32-4mb\":{\"chip\":\"esp32\",\"flash\":4," APP "," FS4 "}}"
#define LDR(proto, size) "\"loaders\":{\"esp32\":{\"proto\":" proto ",\"file\":\"l.bin\",\"size\":" size ",\"sha256\":\"" SHA "\"},\"esp32s3\":{}}"
#define CERTS(size) "\"certs\":{\"seq\":1,\"file\":\"c.bin\",\"size\":" size ",\"sha256\":\"" SHA "\"}"

static fwum_t m;
static fwum_board_t b = {.chip = "esp32", .variant = "esp32-4mb", .appMax = 0x220000, .fsSize = 0xB0000, .loaderMax = 0xC0000, .certsSize = 0x4000};

static const char *variant_c(int layout, const char *chip, bool octal, int cores)
{
    static char v[FWUM_VARIANT_MAX];
    const xzg_layout_t *l = &XZG_LAYOUTS[layout];
    return fwum_variant(v, sizeof(v), chip, octal, cores, l->app_size, l->loader_off, l->webfs_off, l->webfs_size);
}
static const char *variant(int layout, const char *chip, bool octal) { return variant_c(layout, chip, octal, 2); }

static int file_check(const char *path, const char *name)
{
    static char buf[FWUM_MAX + 1];
    FILE *f = fopen(path, "r");
    assert(f);
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    assert(n < FWUM_MAX);
    buf[n] = 0;
    int mb = atoi(strchr(name, '-') + 1);
    const xzg_layout_t *l = xzg_layout_for((uint32_t)mb << 20);
    fwum_board_t d = {.chip = strncmp(name, "esp32s3", 7) ? "esp32" : "esp32s3", .variant = name, .appMax = l->app_size, .fsSize = l->webfs_size,
                      .loaderMax = XZG_LOADER_SIZE, .certsSize = XZG_CERTS_SIZE};
    const char *e = fwum_parse(buf, &d, &m);
    printf("%s: %s app %s %u, fs %s, loader %u proto %u, certs %u\n", name, e ? e : "ok", m.app.file, m.app.size, m.fsRev, m.loader.size, m.loaderProto, m.certs.size);
    return e != NULL;
}

int main(int argc, char **argv)
{
    if (argc == 3) return file_check(argv[1], argv[2]);
    assert(!strcmp(variant(0, "esp32", false), "esp32-4mb") && !strcmp(variant(2, "esp32", false), "esp32-16mb"));
    assert(!strcmp(variant(1, "esp32s3", true), "esp32s3-8mb-octal") && !strcmp(variant(2, "esp32s3", true), "esp32s3-16mb-octal"));
    // one core: its own image or none, never the dual-core one; the other way round as well
    assert(!strcmp(variant_c(0, "esp32", false, 1), "esp32-4mb-solo") && !strcmp(variant_c(1, "esp32", false, 1), "esp32-8mb-solo"));
#define VS "\"variants\":{\"esp32-4mb-solo\":{\"chip\":\"esp32\",\"flash\":4,\"app\":{\"file\":\"solo.bin\",\"size\":1700000,\"sha256\":\"" SHA "\"}," FS4 "}"
    for (int cores = 1; cores <= 2; cores++)
    {
        fwum_board_t c = b;
        c.variant = variant_c(0, "esp32", false, cores);
        const char *file = cores == 1 ? "solo.bin" : "a.bin";
        assert(!fwum_parse(HEAD("2") VS ",\"esp32-4mb\":{\"chip\":\"esp32\",\"flash\":4," APP "," FS4 "}}}", &c, &m) && !strcmp(m.app.file, file));
        assert(!strcmp(fwum_parse(cores == 1 ? HEAD("2") V4 "}" : HEAD("2") VS "}}", &c, &m), "this release has no image for this board"));
    }
    fwum_board_t o = b;
    o.variant = "esp32-4mb-solo"; // one core: a loader without "cores":1 is left alone
    assert(!fwum_parse(HEAD("2") VS "}," LDR("2", "700000") "}", &o, &m) && m.app.size && !m.loader.size);
    assert(!fwum_parse(HEAD("2") VS "}," LDR("2,\"cores\":2", "700000") "}", &o, &m) && !m.loader.size);
    assert(!fwum_parse(HEAD("2") VS "}," LDR("2,\"cores\":1", "700000") "}", &o, &m) && m.loader.size == 700000);
    assert(!fwum_parse(HEAD("2") V4 "," LDR("2,\"cores\":1", "700000") "}", &b, &m) && m.loader.size == 700000);
    char v[FWUM_VARIANT_MAX];
    assert(!*fwum_variant(v, sizeof(v), "esp32", false, 1, 0x180000, 0x230000, 0x330000, 0xB0000)); // foreign table

    assert(!fwum_parse(HEAD("2") V4 "," LDR("2", "700000") "," CERTS("16384") "}", &b, &m));
    assert(m.ts == 1798000000 && !strcmp(m.tag, "nightly") && m.app.size == 1700000 && m.fs.size == 0xB0000 && !strcmp(m.fsRev, "abc1234"));
    assert(m.loader.size == 700000 && m.loaderProto == 2 && m.certs.size == 16384 && m.app.sha[1] == 0x11);
    // loader and certs are optional, and a bad one never blocks the app
    assert(!fwum_parse(HEAD("2") V4 "}", &b, &m) && !m.loader.size && !m.certs.size);
    assert(!fwum_parse(HEAD("2") V4 "," LDR("1", "700000") "}", &b, &m) && !m.loader.size); // older protocol
    assert(!fwum_parse(HEAD("2") V4 "," LDR("2", "786433") "," CERTS("8192") "}", &b, &m) && !m.loader.size && !m.certs.size);
    assert(!fwum_parse(HEAD("2") V4 ",\"loaders\":[],\"certs\":7}", &b, &m) && !m.loader.size && !m.certs.size);
    // schema 1: same entry; its top level (another image) is never a fallback
    assert(!fwum_parse(HEAD("1") APP "," FS4 "," V4 "}", &b, &m));
    assert(!strcmp(fwum_parse(HEAD("1") "\"chip\":\"esp32\"," APP "," FS4 "}", &b, &m), "this release has no image for this board"));
    assert(strstr(fwum_parse(HEAD("3") V4 "}", &b, &m), "schema"));
    assert(fwum_parse("", &b, &m) && fwum_parse("[]", &b, &m) && fwum_parse("{", &b, &m) && fwum_parse("null", &b, &m));

    fwum_board_t d = b;
    d.variant = "esp32-8mb"; assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "no image"));
    d.variant = "";          assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "no image"));
    d = b; d.chip = "esp32s3"; assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "wrong chip"));
    d = b; d.appMax = 1699999; assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "app entry"));
    d = b; d.fsSize = 0xF0000; assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "fs entry")); // smaller than the partition
    d = b; d.fsSize = 0;       assert(strstr(fwum_parse(HEAD("2") V4 "}", &d, &m), "fs entry"));
    d = b; d.loaderMax = d.certsSize = 0; // table without them
    assert(!fwum_parse(HEAD("2") V4 "," LDR("2", "700000") "," CERTS("16384") "}", &d, &m) && !m.loader.size && !m.certs.size);
    puts("fwupdate_manifest_test: all passed");
    return 0;
}
