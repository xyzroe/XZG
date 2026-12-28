// autos_safe_test.c - pure safety logic of the automations glue, main/auto_safe.h (A3); style of ldr_logic_test.c.
// Build: cc -Wall -Wextra -I main -o /tmp/autos_safe tools/test/autos_safe_test.c && /tmp/autos_safe
// Written against A3's draft header in wt-autos-3 (uncommitted at the time, 2026-12-28): auto_crash_t/step/uptime,
// auto_rtc_mark/id, auto_crash_pack/unpack, auto_limit_ok, auto_restart_ok, auto_echo_add/hit, auto_queue_len,
// auto_should_run, auto_dev_in. Behaviour expected from PLAN §7 and SCHEMA C4.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "auto_safe.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static int boot(auto_crash_t *c, bool crash, uint8_t id, uint8_t *dis) { return auto_crash_step(c, crash, id, dis); }

static void test_crash(void)
{
    auto_crash_t c; uint8_t dis;
    CHECK(AUTO_CRASH_RULE_MAX == 2 && AUTO_CRASH_ENGINE_MAX == 3 && AUTO_CRASH_UP_S == 600);
    CHECK(AUTO_CRASH_ENGINE_MAX < 5);   // below LDR_CRASH_MAX: the engine gives up before the loader does

    // clean boots never count; a marker id without a crash is ignored
    memset(&c, 0, sizeof c);
    for (int i = 0; i < 10; i++) CHECK(boot(&c, false, 0, &dis) == AUTO_SAFE_NONE);
    CHECK(boot(&c, false, 7, &dis) == AUTO_SAFE_NONE && dis == 0);
    CHECK(c.n == 0 && c.id_n == 0);

    // 2 crashes with the same id -> disable that rule
    memset(&c, 0, sizeof c);
    CHECK(boot(&c, true, 5, &dis) == AUTO_SAFE_NONE && dis == 0);
    CHECK(c.n == 1 && c.id == 5 && c.id_n == 1);
    CHECK(boot(&c, true, 5, &dis) == AUTO_SAFE_DISABLE_RULE && dis == 5);
    // 3rd crash without uptime (another id) -> engine off; the disabled suspect does not count again
    int r = boot(&c, true, 6, &dis);
    CHECK(r & AUTO_SAFE_ENGINE_OFF);
    CHECK(!(r & AUTO_SAFE_DISABLE_RULE));

    // different ids: no rule disabled, 3rd crash -> safe
    memset(&c, 0, sizeof c);
    CHECK(boot(&c, true, 1, &dis) == AUTO_SAFE_NONE);
    CHECK(boot(&c, true, 2, &dis) == AUTO_SAFE_NONE);
    CHECK(boot(&c, true, 0, &dis) == AUTO_SAFE_ENGINE_OFF && dis == 0);

    // 3 crashes, the last two with the same id: both flags at once
    memset(&c, 0, sizeof c);
    boot(&c, true, 0, &dis); boot(&c, true, 9, &dis);
    r = boot(&c, true, 9, &dis);
    CHECK(r == (AUTO_SAFE_DISABLE_RULE | AUTO_SAFE_ENGINE_OFF) && dis == 9);

    // non-crash resets in between neither count nor clear
    memset(&c, 0, sizeof c);
    boot(&c, true, 3, &dis); boot(&c, false, 0, &dis); boot(&c, false, 0, &dis);
    CHECK(boot(&c, true, 3, &dis) == AUTO_SAFE_DISABLE_RULE && dis == 3);

    // 10 min of uptime clears the counters; suspect id kept only in safe mode
    memset(&c, 0, sizeof c);
    boot(&c, true, 4, &dis); boot(&c, true, 0, &dis);
    auto_crash_uptime(&c, false);
    CHECK(c.n == 0 && c.id_n == 0 && c.id == 0);
    CHECK(boot(&c, true, 4, &dis) == AUTO_SAFE_NONE);   // first crash again
    c = (auto_crash_t){2, 8, 1};
    auto_crash_uptime(&c, true);
    CHECK(c.n == 0 && c.id_n == 0 && c.id == 8);

    // saturation: no wrap to 0 that would hide crashes
    memset(&c, 0, sizeof c);
    int offs = 0;
    for (int i = 0; i < 600; i++) offs += (boot(&c, true, 0, &dis) & AUTO_SAFE_ENGINE_OFF) != 0;
    CHECK(offs == 200);   // every 3rd crash re-signals engine off

    // NVS pack/unpack round trip
    auto_crash_t a = {3, 200, 2}, b = auto_crash_unpack(auto_crash_pack(a));
    CHECK(b.n == 3 && b.id == 200 && b.id_n == 2);
    CHECK(auto_crash_pack((auto_crash_t){0, 0, 0}) == 0);
    b = auto_crash_unpack(0); CHECK(b.n == 0 && b.id == 0 && b.id_n == 0);
}

static void test_rtc(void)
{
    for (int id = 1; id < 256; id++) CHECK(auto_rtc_id(auto_rtc_mark((uint8_t)id)) == id);
    CHECK(auto_rtc_mark(0) == 0 && auto_rtc_id(0) == 0);
    CHECK(auto_rtc_id(0xFFFFFFFFu) == 0);
    CHECK(auto_rtc_id(0x12345678u) == 0);
    CHECK(auto_rtc_id(auto_rtc_mark(5) | 0x100u) == 0);   // corrupted middle byte
    CHECK(auto_rtc_id(auto_rtc_mark(5) ^ 0x80000000u) == 0);
}

static void test_limits(void)
{
    uint32_t last = 0;
    CHECK(auto_limit_ok(1000, &last, AUTO_RADIO_RESET_MS));
    CHECK(!auto_limit_ok(1000 + AUTO_RADIO_RESET_MS - 1, &last, AUTO_RADIO_RESET_MS));
    CHECK(auto_limit_ok(1000 + AUTO_RADIO_RESET_MS, &last, AUTO_RADIO_RESET_MS));
    last = 0;
    CHECK(auto_limit_ok(0, &last, 100) && last != 0);   // now 0 is still remembered
    CHECK(!auto_limit_ok(50, &last, 100));
    last = 0xFFFFFF00u;                                 // ms counter wraps
    CHECK(!auto_limit_ok(0x10, &last, 1000));
    CHECK(auto_limit_ok(0x10 + 1000, &last, 1000));

    uint32_t le = 0;
    CHECK(AUTO_RESTART_UP_S == 600 && AUTO_RESTART_GAP_S == 3600);
    CHECK(!auto_restart_ok(599, 1767225600, &le));       // too early after boot
    CHECK(auto_restart_ok(600, 1767225600, &le) && le == 1767225600);
    CHECK(!auto_restart_ok(5000, 1767225600 + 3599, &le));
    CHECK(auto_restart_ok(5000, 1767225600 + 3600, &le));
    le = 0;
    CHECK(auto_restart_ok(700, 0, &le));                 // clock unset: only the uptime rule applies
}

static void test_echo(void)
{
    auto_echo_t c; memset(&c, 0, sizeof c);
    CHECK(!auto_echo_hit(&c, 1, 1, 100, AUTO_ECHO_ZB_MS));
    auto_echo_add(&c, 0x00124b0000000001ull, 0xabcd, 1000);
    CHECK(auto_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 2999, AUTO_ECHO_ZB_MS));
    CHECK(auto_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 2999, AUTO_ECHO_ZB_MS));   // stays for several reports
    CHECK(!auto_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 3000, AUTO_ECHO_ZB_MS));
    CHECK(!auto_echo_hit(&c, 0x00124b0000000002ull, 0xabcd, 1500, AUTO_ECHO_ZB_MS));
    CHECK(!auto_echo_hit(&c, 0x00124b0000000001ull, 0xabce, 1500, AUTO_ECHO_ZB_MS));
    // re-adding refreshes, does not take a new slot
    auto_echo_add(&c, 0x00124b0000000001ull, 0xabcd, 2500);
    CHECK(auto_echo_hit(&c, 0x00124b0000000001ull, 0xabcd, 4000, AUTO_ECHO_ZB_MS));
    // ring: 8 newer entries push the first one out
    memset(&c, 0, sizeof c);
    for (int i = 0; i <= AUTO_ECHO_N; i++) auto_echo_add(&c, (uint64_t)i + 1, 7, 5000);
    CHECK(!auto_echo_hit(&c, 1, 7, 5001, AUTO_ECHO_ZB_MS));
    for (int i = 2; i <= AUTO_ECHO_N + 1; i++) CHECK(auto_echo_hit(&c, (uint64_t)i, 7, 5001, AUTO_ECHO_ZB_MS));
    // mqtt window is shorter; now_ms 0 counts as a real time
    memset(&c, 0, sizeof c);
    auto_echo_add(&c, 0, 99, 0);
    CHECK(auto_echo_hit(&c, 0, 99, 500, AUTO_ECHO_MQ_MS));
    CHECK(!auto_echo_hit(&c, 0, 99, 1001, AUTO_ECHO_MQ_MS));
}

static void test_misc(void)
{
    CHECK(auto_queue_len(false) == 16 && auto_queue_len(true) == 32);
    CHECK(!auto_should_run(true, false, 59999, 60000));
    CHECK(auto_should_run(true, false, 60000, 60000));
    CHECK(!auto_should_run(false, false, 99999, 60000));
    CHECK(!auto_should_run(true, true, 99999, 60000));
    uint64_t l[] = {1, 5, 0xa4c138000001ull, 0x00124b0000000001ull, 0xFFFFFFFFFFFFFFFFull};
    for (int i = 0; i < 5; i++) CHECK(auto_dev_in(l, 5, l[i]));
    CHECK(!auto_dev_in(l, 5, 2) && !auto_dev_in(l, 5, 0) && !auto_dev_in(l, 5, 0x00124b0000000002ull));
    CHECK(!auto_dev_in(l, 0, 1));
    CHECK(auto_dev_in(NULL, -1, 42));
}

int main(void)
{
    test_crash();
    test_rtc();
    test_limits();
    test_echo();
    test_misc();
    printf("autos_safe_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
