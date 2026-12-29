// automation_safe_test.c - pure safety logic of the automations glue, main/automation_safe.h (A3); style of ldr_logic_test.c.
// Build: cc -Wall -Wextra -I main -o /tmp/au_safe tools/test/automation_safe_test.c && /tmp/au_safe
// Written against A3's draft header in wt-automation-3 (uncommitted at the time, 2026-12-28): au_crash_t/step/uptime,
// au_rtc_mark/id, au_crash_pack/unpack, au_limit_ok, au_restart_ok, au_echo_add/hit, au_queue_len,
// au_should_run, au_dev_in. Behaviour expected from PLAN §7 and SCHEMA C4.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "automation_safe.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static int boot(au_crash_t *c, bool crash, uint8_t id, uint8_t *dis) { return au_crash_step(c, crash, id, dis); }

static void test_crash(void)
{
    au_crash_t c; uint8_t dis;
    CHECK(AU_CRASH_RULE_MAX == 2 && AU_CRASH_ENGINE_MAX == 3 && AU_CRASH_UP_S == 600);
    CHECK(AU_CRASH_ENGINE_MAX < 5);   // below LDR_CRASH_MAX: the engine gives up before the loader does

    // clean boots never count; a marker id without a crash is ignored
    memset(&c, 0, sizeof c);
    for (int i = 0; i < 10; i++) CHECK(boot(&c, false, 0, &dis) == AU_SAFE_NONE);
    CHECK(boot(&c, false, 7, &dis) == AU_SAFE_NONE && dis == 0);
    CHECK(c.n == 0 && c.id_n == 0);

    // 2 crashes with the same id -> disable that rule
    memset(&c, 0, sizeof c);
    CHECK(boot(&c, true, 5, &dis) == AU_SAFE_NONE && dis == 0);
    CHECK(c.n == 1 && c.id == 5 && c.id_n == 1);
    CHECK(boot(&c, true, 5, &dis) == AU_SAFE_DISABLE_RULE && dis == 5);
    // 3rd crash without uptime (another id) -> engine off; the disabled suspect does not count again
    int r = boot(&c, true, 6, &dis);
    CHECK(r & AU_SAFE_ENGINE_OFF);
    CHECK(!(r & AU_SAFE_DISABLE_RULE));

    // different ids: no rule disabled, 3rd crash -> safe
    memset(&c, 0, sizeof c);
    CHECK(boot(&c, true, 1, &dis) == AU_SAFE_NONE);
    CHECK(boot(&c, true, 2, &dis) == AU_SAFE_NONE);
    CHECK(boot(&c, true, 0, &dis) == AU_SAFE_ENGINE_OFF && dis == 0);

    // 3 crashes, the last two with the same id: both flags at once
    memset(&c, 0, sizeof c);
    boot(&c, true, 0, &dis); boot(&c, true, 9, &dis);
    r = boot(&c, true, 9, &dis);
    CHECK(r == (AU_SAFE_DISABLE_RULE | AU_SAFE_ENGINE_OFF) && dis == 9);

    // non-crash resets in between neither count nor clear
    memset(&c, 0, sizeof c);
    boot(&c, true, 3, &dis); boot(&c, false, 0, &dis); boot(&c, false, 0, &dis);
    CHECK(boot(&c, true, 3, &dis) == AU_SAFE_DISABLE_RULE && dis == 3);

    // 10 min of uptime clears the counters; suspect id kept only in safe mode
    memset(&c, 0, sizeof c);
    boot(&c, true, 4, &dis); boot(&c, true, 0, &dis);
    au_crash_uptime(&c, false);
    CHECK(c.n == 0 && c.id_n == 0 && c.id == 0);
    CHECK(boot(&c, true, 4, &dis) == AU_SAFE_NONE);   // first crash again
    c = (au_crash_t){2, 8, 1};
    au_crash_uptime(&c, true);
    CHECK(c.n == 0 && c.id_n == 0 && c.id == 8);

    // saturation: no wrap to 0 that would hide crashes
    memset(&c, 0, sizeof c);
    int offs = 0;
    for (int i = 0; i < 600; i++) offs += (boot(&c, true, 0, &dis) & AU_SAFE_ENGINE_OFF) != 0;
    CHECK(offs == 200);   // every 3rd crash re-signals engine off

    // NVS pack/unpack round trip
    au_crash_t a = {3, 200, 2}, b = au_crash_unpack(au_crash_pack(a));
    CHECK(b.n == 3 && b.id == 200 && b.id_n == 2);
    CHECK(au_crash_pack((au_crash_t){0, 0, 0}) == 0);
    b = au_crash_unpack(0); CHECK(b.n == 0 && b.id == 0 && b.id_n == 0);
}

static void test_rtc(void)
{
    for (int id = 1; id < 256; id++) CHECK(au_rtc_id(au_rtc_mark((uint8_t)id)) == id);
    CHECK(au_rtc_mark(0) == 0 && au_rtc_id(0) == 0);
    CHECK(au_rtc_id(0xFFFFFFFFu) == 0);
    CHECK(au_rtc_id(0x12345678u) == 0);
    CHECK(au_rtc_id(au_rtc_mark(5) | 0x100u) == 0);   // corrupted middle byte
    CHECK(au_rtc_id(au_rtc_mark(5) ^ 0x80000000u) == 0);
}

static void test_limits(void)
{
    uint32_t last = 0;
    CHECK(au_limit_ok(1000, &last, AU_RADIO_RESET_MS));
    CHECK(!au_limit_ok(1000 + AU_RADIO_RESET_MS - 1, &last, AU_RADIO_RESET_MS));
    CHECK(au_limit_ok(1000 + AU_RADIO_RESET_MS, &last, AU_RADIO_RESET_MS));
    last = 0;
    CHECK(au_limit_ok(0, &last, 100) && last != 0);   // now 0 is still remembered
    CHECK(!au_limit_ok(50, &last, 100));
    last = 0xFFFFFF00u;                                 // ms counter wraps
    CHECK(!au_limit_ok(0x10, &last, 1000));
    CHECK(au_limit_ok(0x10 + 1000, &last, 1000));

    uint32_t le = 0;
    CHECK(AU_RESTART_UP_S == 600 && AU_RESTART_GAP_S == 3600);
    CHECK(!au_restart_ok(599, 1767225600, &le));       // too early after boot
    CHECK(au_restart_ok(600, 1767225600, &le) && le == 1767225600);
    CHECK(!au_restart_ok(5000, 1767225600 + 3599, &le));
    CHECK(au_restart_ok(5000, 1767225600 + 3600, &le));
    le = 0;
    CHECK(au_restart_ok(700, 0, &le));                 // clock unset: only the uptime rule applies
}

static void test_echo(void)
{
    au_echo_t c; memset(&c, 0, sizeof c);
    CHECK(!au_echo_hit(&c, 1, 1, 100, AU_ECHO_ZB_MS));
    au_echo_add(&c, 0x00124b0000000001ull, 0xabcd, 1000);
    CHECK(au_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 2999, AU_ECHO_ZB_MS));
    CHECK(au_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 2999, AU_ECHO_ZB_MS));   // stays for several reports
    CHECK(!au_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 3000, AU_ECHO_ZB_MS));
    CHECK(!au_echo_hit(&c, 0x00124b0000000002ull, 0xabcd, 1500, AU_ECHO_ZB_MS));
    CHECK(!au_echo_hit(&c, 0x00124b0000000001ull, 0xabce, 1500, AU_ECHO_ZB_MS));
    // re-adding refreshes, does not take a new slot
    au_echo_add(&c, 0x00124b0000000001ull, 0xabcd, 2500);
    CHECK(au_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 4000, AU_ECHO_ZB_MS));
    // ring: 8 newer entries push the first one out
    memset(&c, 0, sizeof c);
    for (int i = 0; i <= AU_ECHO_N; i++) au_echo_add(&c, (uint64_t)i + 1, 7, 5000);
    CHECK(!au_echo_hit(&c, 1, 7, 5001, AU_ECHO_ZB_MS));
    for (int i = 2; i <= AU_ECHO_N + 1; i++) CHECK(au_echo_hit(&c, (uint64_t)i, 7, 5001, AU_ECHO_ZB_MS));
    // mqtt window (3 s: the MQTT task may send an enqueued message ~1 s later); now_ms 0 counts as a real time
    memset(&c, 0, sizeof c);
    au_echo_add(&c, 0, 99, 0);
    CHECK(au_echo_hit(&c, 0, 99, 1500, AU_ECHO_MQ_MS));
    CHECK(!au_echo_hit(&c, 0, 99, 3001, AU_ECHO_MQ_MS));
}

static void test_misc(void)
{
    CHECK(au_queue_len(false) == 16 && au_queue_len(true) == 32);
    CHECK(!au_should_run(true, false, 59999, 60000));
    CHECK(au_should_run(true, false, 60000, 60000));
    CHECK(!au_should_run(false, false, 99999, 60000));
    CHECK(!au_should_run(true, true, 99999, 60000));
    uint64_t l[] = {1, 5, 0xa4c138000001ull, 0x00124b0000000001ull, 0xFFFFFFFFFFFFFFFFull};
    for (int i = 0; i < 5; i++) CHECK(au_dev_in(l, 5, l[i]));
    CHECK(!au_dev_in(l, 5, 2) && !au_dev_in(l, 5, 0) && !au_dev_in(l, 5, 0x00124b0000000002ull));
    CHECK(!au_dev_in(l, 0, 1));
    CHECK(au_dev_in(NULL, -1, 42));
}

static void t_raw_val(void)
{
    char v[24];
    au_raw_val(v, sizeof v, "ON", 2);        CHECK(!strcmp(v, "\"ON\""));
    au_raw_val(v, sizeof v, "21.5", 4);      CHECK(!strcmp(v, "21.5"));
    au_raw_val(v, sizeof v, "-7", 2);        CHECK(!strcmp(v, "-7"));
    au_raw_val(v, sizeof v, "true", 4);      CHECK(!strcmp(v, "true"));
    au_raw_val(v, sizeof v, "\"x\"", 3);   CHECK(!strcmp(v, "\"x\""));
    au_raw_val(v, sizeof v, "{\"a\":1}", 7); CHECK(!strcmp(v, "{\"a\":1}"));
    au_raw_val(v, sizeof v, "a\"b", 3);     CHECK(!strcmp(v, "a\"b"));
    au_raw_val(v, sizeof v, "", 0);          CHECK(!strcmp(v, ""));
    au_raw_val(v, sizeof v, NULL, 5);        CHECK(!strcmp(v, ""));
    au_raw_val(v, 8, "abcdefghij", 10);      CHECK(!strcmp(v, "abcdefg"));   // too long to quote: raw, cut
    au_raw_val(v, sizeof v, "12abc", 5);     CHECK(!strcmp(v, "\"12abc\""));
}

int main(void)
{
    t_raw_val();
    test_crash();
    test_rtc();
    test_limits();
    test_echo();
    test_misc();
    printf("automation_safe_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
