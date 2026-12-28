// test_fuzz.c - mutated/random JSON into autos_compile, then random events/ticks into the engine, under ASan+UBSan.
// Loop mode (default): FUZZ_SECS (default 10) seconds, seed FUZZ_SEED. libFuzzer mode: build with -DLIBFUZZER.
#include "harness.h"

static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static const char *TOKENS[] = {"{", "}", "[", "]", ",", ":", "\"", "\\", "\\u0000", "\"t\"", "\"a\"", "\"c\"", "\"id\"",
    "\"when\"", "\"do\"", "\"if\"", "\"else\"", "\"of\"", "\"any\"", "\"not\"", "\"zb\"", "\"wait\"", "\"var\"", "\"rule\"",
    "\"mqtt\"", "\"time\"", "\"sunset\"", "\"{{val}}\"", "\"{{var.x}}\"", "\"group_1\"", "\"0x00124b0000000001\"",
    "-1", "0", "1", "255", "256", "86401", "1e308", "-1e308", "NaN", "true", "false", "null", "\"cross\"", "\"for\"",
    "\"a4:c1:38:00:00:01\"", "\"~/x\"", "\"#\"", "\"+\""};
#define NTOK (int)(sizeof TOKENS / sizeof TOKENS[0])

static void exercise(const char *buf, size_t n, const au_limits_t *L, uint32_t mask)
{
    au_err_t e;
    au_set_t *s = autos_compile(buf, n, L, mask, &e);
    if (!s) {
        if (memchr(e.path, 0, sizeof e.path) == NULL || memchr(e.msg, 0, sizeof e.msg) == NULL) { g_fail++; fprintf(stderr, "  err not NUL-terminated\n"); }
        if (e.code <= AU_OK || e.code > AU_E_NOMEM) { g_fail++; fprintf(stderr, "  bad err code %d\n", e.code); }
        return;
    }
    g_pass++;
    uint64_t d[64]; autos_devs(s, d, 64);
    au_mqtt_filter_t f[8]; int nf = autos_mqtt_filters(s, f, 8);
    for (int i = 0; i < nf && i < 8; i++) if (!f[i].topic) { g_fail++; fprintf(stderr, "  NULL filter topic\n"); }
    (void)autos_subs(s);
    autos_engine_swap(s);
    for (int i = 0; i < 40; i++) {
        au_event_t ev; memset(&ev, 0, sizeof ev);
        ev.src = 1 + rnd() % 8; ev.kind = 1 + rnd() % (AU_K__COUNT - 1); ev.ep = rnd() % 4; ev.flags = rnd() & 1;
        ev.dev = (rnd() & 1) ? D1 : (rnd() & 1) ? MAC1 : ((uint64_t)rnd() << 32 | rnd());
        ev.prop = rnd() % 4; ev.inst = rnd() % 3; ev.t = g_now;
        const char *vals[] = {"1", "21.5", "\"ON\"", "true", "-9999999", "\"\"", "{\"x\":1}", "nan", "\"{{val}}\""};
        snprintf(ev.val, sizeof ev.val, "%s", vals[rnd() % 9]); snprintf(ev.old, sizeof ev.old, "%s", vals[rnd() % 9]);
        snprintf(ev.key, sizeof ev.key, "%s", (rnd() & 1) ? "t" : "occupancy");
        ev.key_h = autos_hash(ev.key);
        autos_engine_event(&ev);
        if (rnd() % 4 == 0) { g_now += rnd() % 5000; if (g_epoch) g_epoch += 1; autos_engine_tick(g_now); }
        if (rnd() % 16 == 0) autos_engine_run((uint8_t)(rnd() % 8));
        if (rnd() % 16 == 0) autos_engine_enable((uint8_t)(rnd() % 8), rnd() & 1);
    }
    char out[512]; autos_engine_status_json(out, (rnd() & 1) ? sizeof out : rnd() % 64);
    if (g_nrec > REC_MAX / 2) clear_rec();
}

#ifdef LIBFUZZER
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static int init; if (!init) { init = 1; reset_port(); g_epoch = 1767225600; }
    exercise((const char *)data, size, &L_SMALL, AU_BLK_ALL);
    return 0;
}
#else
int main(void)
{
    set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
    const char *secs_s = getenv("FUZZ_SECS"), *seed_s = getenv("FUZZ_SEED");
    double secs = secs_s ? atof(secs_s) : 10.0;
    if (seed_s) rng = (uint32_t)strtoul(seed_s, NULL, 0) | 1;
    size_t en; char *ex = read_file(EXAMPLE_JSON, &en);
    g_test = "fuzz";
    reset_port(); g_epoch = 1767225600; g_port.lat = 52.5f; g_port.lon = 13.4f;
    time_t t0 = time(NULL); long iters = 0, ok0 = 0;
    char *buf = malloc(32768);
    while (difftime(time(NULL), t0) < secs) {
        size_t n;
        int mode = rnd() % 4;
        if (mode == 0) {                       // random bytes
            n = rnd() % 512; for (size_t i = 0; i < n; i++) buf[i] = (char)rnd();
        } else if (mode == 1) {                // token soup
            n = 0; int nt = rnd() % 200;
            for (int i = 0; i < nt && n < 30000; i++) { const char *t = TOKENS[rnd() % NTOK]; size_t l = strlen(t); memcpy(buf + n, t, l); n += l; }
        } else {                               // mutate example.json
            memcpy(buf, ex, en); n = en;
            int muts = 1 + rnd() % 6;
            for (int m = 0; m < muts; m++) {
                size_t p = n ? rnd() % n : 0;
                switch (rnd() % 4) {
                case 0: buf[p] = (char)rnd(); break;                                 // flip
                case 1: if (n) { memmove(buf + p, buf + p + 1, n - p - 1); n--; } break; // delete
                case 2: { const char *t = TOKENS[rnd() % NTOK]; size_t l = strlen(t);  // insert token
                          if (n + l < 30000) { memmove(buf + p + l, buf + p, n - p); memcpy(buf + p, t, l); n += l; } } break;
                case 3: n = p; break;                                                // truncate
                }
            }
        }
        const au_limits_t *L = (rnd() & 1) ? &L_SMALL : &L_BIG;
        uint32_t mask = (rnd() % 3) ? AU_BLK_ALL : rnd() & AU_BLK_ALL;
        int p0 = g_pass;
        // exact-size heap copy so ASan catches reads past n (input is not NUL-terminated)
        char *in = malloc(n ? n : 1); memcpy(in, buf, n);
        exercise(in, n, L, mask);
        free(in);
        ok0 += g_pass > p0; iters++;
    }
    autos_engine_swap(NULL);
    free(buf); free(ex);
    printf("fuzz: %ld inputs in %.0f s, %ld compiled\n", iters, secs, ok0);
    if (iters && !ok0) { fprintf(stderr, "  FAIL no input compiled (mutations of example.json should sometimes pass)\n"); g_fail++; }
    return finish("test_fuzz");
}
#endif
