// cc -I main -o /tmp/i18n_dev_test tools/test/i18n_dev_test.c && /tmp/i18n_dev_test [websrc/json/*.json]
#include <stdio.h>
#include <stdlib.h>
#include "i18n_logic.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// whitespace stripping fed in pieces of step bytes
static size_t mini(const char *s, size_t n, size_t step, char *out)
{
    i18n_min_t m = {0};
    size_t k = 0;
    for (size_t i = 0; i < n; i += step) k += i18n_min_feed(&m, s + i, i + step > n ? n - i : step, out + k);
    return k;
}

static bool ok(const char *s, size_t step)
{
    i18n_jv_t v;
    i18n_jv_init(&v);
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i += step)
        if (!i18n_jv_feed(&v, s + i, i + step > n ? n - i : step)) return false;
    return i18n_jv_done(&v);
}

int main(int argc, char **argv)
{
    const char *good[] = {"{}", " {\"a\":\"b\"} \n", "{\"a\":{\"b\":\"c\\\"\\u00e9\",\"d\":[1,2.5e3,true,null]},\"e\":{}}", "{\"a\":[]}"};
    const char *bad[] = {"", "[]", "\"x\"", "{", "{\"a\"}", "{\"a\":}", "{\"a\":\"b\",}", "{\"a\":\"b\"}x", "{\"a\":\"b\nc\"}",
                         "{\"a\":\"\\x\"}", "{\"a\":\"\\u12g4\"}", "{a:1}", "{\"a\":[}", "{\"a\":1]}", "{\"a\":\"b\"}{}", "{,}",
                         "{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{}}}}}}}}}}}}}}}}}"};
    for (size_t step = 1; step <= 7; step += 3)
    {
        for (size_t i = 0; i < sizeof(good) / sizeof(*good); i++) CHECK(ok(good[i], step));
        for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++)
            if (ok(bad[i], step)) { printf("FAIL accepted #%zu step %zu\n", i, step); fails++; }
    }
    CHECK(i18n_lang_ok("ru") && i18n_lang_ok("en") && !i18n_lang_ok("xx") && !i18n_lang_ok("") && !i18n_lang_ok(NULL));
    CHECK(i18n_backoff_s(1) == 30 && i18n_backoff_s(2) == 60 && i18n_backoff_s(20) == 3600);
    for (size_t step = 1; step <= 7; step += 3)
    {
        const char *in = " {\n  \"a b\" : \"x \\\" \\\\ \\n y\",\t\"c\" : [ 1 , true ]\r\n} \n";
        const char *want = "{\"a b\":\"x \\\" \\\\ \\n y\",\"c\":[1,true]}";
        char out[128];
        size_t k = mini(in, strlen(in), step, out);
        out[k] = 0;
        if (strcmp(out, want)) { printf("FAIL min step %zu: %s\n", step, out); fails++; }
    }
    for (int a = 1; a < argc; a++) // the real language files pass in 1 kB chunks; stripped they stay valid
    {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { CHECK(0); continue; }
        i18n_jv_t v;
        i18n_jv_init(&v);
        char b[1024];
        size_t n;
        bool r = true;
        static char raw[I18N_FILE_MAX + 1], st[I18N_FILE_MAX + 1], st2[I18N_FILE_MAX + 1];
        size_t len = 0;
        while ((n = fread(b, 1, sizeof b, f)) > 0)
        {
            r = r && i18n_jv_feed(&v, b, n);
            if (len + n <= I18N_FILE_MAX) memcpy(raw + len, b, n);
            len += n;
        }
        fclose(f);
        if (!(r && i18n_jv_done(&v)) || len > I18N_FILE_MAX) { printf("FAIL %s\n", argv[a]); fails++; continue; }
        size_t k = mini(raw, len, 1024, st), k2 = mini(st, k, 1, st2);
        st[k] = 0;
        if (!ok(st, 1000) && k) { printf("FAIL stripped %s\n", argv[a]); fails++; }
        if (k2 != k || memcmp(st, st2, k)) { printf("FAIL strip not stable %s\n", argv[a]); fails++; }
        printf("%s: %zu bytes, %zu stored\n", argv[a], len, k);
    }
    printf(fails ? "%d failed\n" : "i18n_dev_test: ok\n", fails);
    return fails != 0;
}
