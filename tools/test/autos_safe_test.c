// autos_safe_test.c - safe-mode crash counter logic of main/auto_safe.h (A3), same style as ldr_logic_test.c.
// Build: cc -I main -o /tmp/autos_safe tools/test/autos_safe_test.c && /tmp/autos_safe
//
// ASSUMED API of main/auto_safe.h (A2 wrote this test before A3's header existed; derived from PLAN §7.3 / SCHEMA C4):
//   #define AUTO_SAFE_RULE_MAX  2    // crashes with the same running rule id -> that rule is disabled
//   #define AUTO_SAFE_CRASH_MAX 3    // crash resets without AUTO_SAFE_UP_S of uptime -> engine off (safe mode)
//   #define AUTO_SAFE_UP_S      600  // uptime after which the crash counters are cleared
//   typedef struct { uint8_t crashes; uint8_t id; uint8_t id_n; bool safe; } auto_safe_t;   // persisted in NVS auto/crash
//   // At boot. crash_reset = panic/WDT reset reason, rtc_id = RTC_NOINIT running-rule marker (0 = idle).
//   // Only a crash counts; other resets neither count nor clear (ldr_crash_step semantics).
//   // Returns the rule id to disable (on:false written back), 0 = none. Sets s->safe at AUTO_SAFE_CRASH_MAX.
//   static inline uint8_t auto_safe_boot(auto_safe_t *s, bool crash_reset, uint8_t rtc_id);
//   // Called with the uptime (s); at >= AUTO_SAFE_UP_S clears crashes/id/id_n (not safe).
//   static inline void auto_safe_uptime(auto_safe_t *s, uint32_t up_s);
//   // POST /api/auto/safe {"off":true} / MQTT cmd/autos ON: leaves safe mode and clears all counters.
//   static inline void auto_safe_off(auto_safe_t *s);
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "auto_safe.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    auto_safe_t s;
    CHECK(AUTO_SAFE_RULE_MAX == 2 && AUTO_SAFE_CRASH_MAX == 3 && AUTO_SAFE_UP_S == 600);
    CHECK(AUTO_SAFE_CRASH_MAX < 5);   // below LDR_CRASH_MAX: the engine gives up before the loader does

    // clean boots never count
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 10; i++) CHECK(auto_safe_boot(&s, false, 0) == 0);
    CHECK(s.crashes == 0 && !s.safe);
    // a stale RTC id without a crash reset (e.g. power-on garbage, sw restart) is ignored
    CHECK(auto_safe_boot(&s, false, 7) == 0);
    CHECK(s.crashes == 0 && s.id_n == 0);

    // 2 crashes with the same id -> that rule disabled, engine stays on
    memset(&s, 0, sizeof s);
    CHECK(auto_safe_boot(&s, true, 5) == 0);
    CHECK(s.crashes == 1 && !s.safe);
    CHECK(auto_safe_boot(&s, true, 5) == 5);
    CHECK(!s.safe);
    // a disabled suspect does not count again for the next rule
    CHECK(auto_safe_boot(&s, true, 6) == 0);
    // ... but it is the 3rd crash without 10 min of uptime: safe mode
    CHECK(s.safe);

    // different ids: no rule disabled, 3rd crash -> safe
    memset(&s, 0, sizeof s);
    CHECK(auto_safe_boot(&s, true, 1) == 0);
    CHECK(auto_safe_boot(&s, true, 2) == 0);
    CHECK(!s.safe);
    CHECK(auto_safe_boot(&s, true, 0) == 0);
    CHECK(s.safe);

    // non-crash resets in between neither count nor clear
    memset(&s, 0, sizeof s);
    auto_safe_boot(&s, true, 3);
    auto_safe_boot(&s, false, 0);
    CHECK(auto_safe_boot(&s, true, 3) == 3);

    // uptime >= 600 s clears the counters, shorter uptime does not
    memset(&s, 0, sizeof s);
    auto_safe_boot(&s, true, 4);
    auto_safe_boot(&s, true, 0);
    auto_safe_uptime(&s, 599);
    CHECK(s.crashes == 2);
    auto_safe_uptime(&s, 600);
    CHECK(s.crashes == 0 && s.id_n == 0);
    CHECK(auto_safe_boot(&s, true, 4) == 0);   // first crash again
    CHECK(!s.safe);

    // uptime does not leave safe mode; only auto_safe_off does
    memset(&s, 0, sizeof s);
    auto_safe_boot(&s, true, 0); auto_safe_boot(&s, true, 0); auto_safe_boot(&s, true, 0);
    CHECK(s.safe);
    auto_safe_uptime(&s, 3600);
    CHECK(s.safe);
    auto_safe_off(&s);
    CHECK(!s.safe && s.crashes == 0 && s.id == 0 && s.id_n == 0);

    // crash counter saturates instead of wrapping
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 300; i++) auto_safe_boot(&s, true, 0);
    CHECK(s.safe && s.crashes >= AUTO_SAFE_CRASH_MAX);

    printf(fails ? "autos_safe_test: %d FAILED\n" : "autos_safe_test: all passed%.0d\n", fails);
    return fails != 0;
}
