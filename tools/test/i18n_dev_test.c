// cc -I main -o /tmp/i18n_dev_test tools/test/i18n_dev_test.c && /tmp/i18n_dev_test [websrc/json/*.json]
#include <stdio.h>
#include <stdlib.h>
#include "i18n_logic.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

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
    for (int a = 1; a < argc; a++) // the real language files pass in 1 kB chunks
    {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { CHECK(0); continue; }
        i18n_jv_t v;
        i18n_jv_init(&v);
        char b[1024];
        size_t n;
        bool r = true;
        while ((n = fread(b, 1, sizeof b, f)) > 0) r = r && i18n_jv_feed(&v, b, n);
        fclose(f);
        if (!(r && i18n_jv_done(&v))) { printf("FAIL %s\n", argv[a]); fails++; }
    }
    printf(fails ? "%d failed\n" : "i18n_dev_test: ok\n", fails);
    return fails != 0;
}
