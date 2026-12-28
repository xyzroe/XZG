// test_time.c - time trigger/condition: HH:MM, days mask, midnight wrap, sunrise/sunset vs reference, polar, DST.
#include "harness.h"

#define R(body) "{\"v\":1,\"rules\":[" body "]}"
#define LOGDO "\"do\":[{\"a\":\"log\",\"text\":\"fired\"}]"

// run the day of local date y-m-d from 00:00 to 23:59:59 in 1 s steps; record local minute-of-day of each fire of rule 1
static int g_fire_min[8]; static int g_nfire;
static void run_day(int y, int mo, int d)
{
    g_nfire = 0;
    g_epoch = mk_local(y, mo, d, 0, 0);
    time_t end = mk_local(y, mo, d + 1, 0, 0);
    int last = count_res(1, "ok");
    while (g_epoch < end) {
        g_epoch++; g_now += 1000;
        autos_engine_tick(g_now);
        int c = count_res(1, "ok");
        if (c != last) {
            struct tm lt; localtime_r(&g_epoch, &lt);
            if (g_nfire < 8) g_fire_min[g_nfire] = lt.tm_hour * 60 + lt.tm_min;
            g_nfire++; last = c;
            if (g_nrec > REC_MAX - 8) { clear_rec(); last = 0; }
        }
    }
}

TEST(t_at_hhmm_days)
{
    set_tz("UTC0");
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"07:30\",\"days\":1}]," LOGDO "}"));   // Mondays only
    run_day(2026, 12, 28);   // Monday
    CHECK_EQ_INT(g_nfire, 1);
    if (g_nfire) CHECK_EQ_INT(g_fire_min[0], 7 * 60 + 30);
    run_day(2026, 12, 29);   // Tuesday
    CHECK_EQ_INT(g_nfire, 0);
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"23:59\",\"days\":64}]," LOGDO "}"));  // Sunday
    run_day(2027, 1, 3);
    CHECK_EQ_INT(g_nfire, 1);
    run_day(2027, 1, 2);
    CHECK_EQ_INT(g_nfire, 0);
}

TEST(t_unset_clock_no_fire)
{
    set_tz("UTC0");
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"00:00\"}]," LOGDO "}"));
    g_epoch = 0;
    for (int i = 0; i < 3 * 86400; i += 30) { g_now += 30000; autos_engine_tick(g_now); }
    CHECK_EQ_INT(count_res(1, "ok"), 0);
}

static int cond_at(int y, int mo, int d, int h, int mi)
{
    g_epoch = mk_local(y, mo, d, h, mi);
    clear_rec();
    ev_sys(AU_K_BOOT, NULL);
    return count_res(1, "ok");
}

TEST(t_cond_window_midnight)
{
    set_tz("UTC0");
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"time\",\"from\":\"22:00\",\"to\":\"06:00\"}]," LOGDO "}"));
    CHECK_EQ_INT(cond_at(2026, 12, 28, 23, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 2, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 22, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 12, 0), 0);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 6, 1), 0);
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"time\",\"from\":\"08:00\",\"to\":\"17:00\"}]," LOGDO "}"));
    CHECK_EQ_INT(cond_at(2026, 12, 28, 12, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 7, 59), 0);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 18, 0), 0);
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"time\",\"from\":\"08:00\",\"to\":\"08:00\"}]," LOGDO "}"));
    CHECK_EQ_INT(cond_at(2026, 12, 28, 8, 0), 0);   // from == to: never
    CHECK_EQ_INT(cond_at(2026, 12, 28, 20, 0), 0);
    // days condition: bit0 = Monday
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"days\",\"days\":96}]," LOGDO "}"));   // Sat+Sun
    CHECK_EQ_INT(cond_at(2027, 1, 2, 12, 0), 1);
    CHECK_EQ_INT(cond_at(2027, 1, 3, 12, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 28, 12, 0), 0);
}

typedef struct { const char *name, *tz; float lat, lon; int y, mo, d; int rise, set; } sunref_t;
// Reference local times (timeanddate.com / NOAA, rounded to the minute)
static const sunref_t SUN[] = {
    {"Berlin summer", "CET-1CEST,M3.5.0,M10.5.0/3", 52.52f, 13.405f, 2026, 6, 21, 4 * 60 + 43, 21 * 60 + 33},
    {"Berlin winter", "CET-1CEST,M3.5.0,M10.5.0/3", 52.52f, 13.405f, 2026, 12, 21, 8 * 60 + 15, 15 * 60 + 54},
    {"Kyiv summer", "EET-2EEST,M3.5.0/3,M10.5.0/4", 50.45f, 30.52f, 2026, 6, 21, 4 * 60 + 46, 21 * 60 + 12},
    {"Kyiv winter", "EET-2EEST,M3.5.0/3,M10.5.0/4", 50.45f, 30.52f, 2026, 12, 21, 7 * 60 + 56, 15 * 60 + 55},
};
#define SUN_TOL 4

TEST(t_sun_reference)
{
    for (size_t i = 0; i < sizeof SUN / sizeof SUN[0]; i++) {
        const sunref_t *s = &SUN[i];
        set_tz(s->tz);
        for (int which = 0; which < 2; which++) {
            reset_port();
            g_port.lat = s->lat; g_port.lon = s->lon;
            LOAD(which ? R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunset\"}]," LOGDO "}")
                       : R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunrise\"}]," LOGDO "}"));
            run_day(s->y, s->mo, s->d);
            int want = which ? s->set : s->rise;
            int ok = g_nfire == 1 && abs(g_fire_min[0] - want) <= SUN_TOL;
            if (!ok) fprintf(stderr, "  %s %s: fires=%d at %02d:%02d want %02d:%02d\n", s->name, which ? "sunset" : "sunrise",
                             g_nfire, g_nfire ? g_fire_min[0] / 60 : 0, g_nfire ? g_fire_min[0] % 60 : 0, want / 60, want % 60);
            CHECK(ok);
        }
    }
    // offset: sunrise + 30 in Berlin winter
    set_tz(SUN[1].tz); reset_port(); g_port.lat = SUN[1].lat; g_port.lon = SUN[1].lon;
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunrise\",\"off\":30}]," LOGDO "}"));
    run_day(2026, 12, 21);
    CHECK(g_nfire == 1 && abs(g_fire_min[0] - (SUN[1].rise + 30)) <= SUN_TOL);
    // sun condition: from sunset to 23:30 (example rule 1)
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"time\",\"from\":\"sunset\",\"from_off\":-15,\"to\":\"23:30\"}]," LOGDO "}"));
    CHECK_EQ_INT(cond_at(2026, 12, 21, 16, 0), 1);
    CHECK_EQ_INT(cond_at(2026, 12, 21, 15, 0), 0);
    CHECK_EQ_INT(cond_at(2026, 12, 21, 23, 45), 0);
    set_tz("UTC0");
}

TEST(t_sun_unknown_location_and_polar)
{
    set_tz("UTC0");
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunrise\"}]," LOGDO "}"));   // lat/lon 0/0 = unknown
    run_day(2026, 6, 21);
    CHECK_EQ_INT(g_nfire, 0);
    // Tromso: polar night in December, midnight sun in June: no event at all
    set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
    for (int which = 0; which < 2; which++) {
        reset_port(); g_port.lat = 69.65f; g_port.lon = 18.96f;
        LOAD(which ? R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunset\"}]," LOGDO "}")
                   : R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunrise\"}]," LOGDO "}"));
        run_day(2026, 12, 21); CHECK_EQ_INT(g_nfire, 0);
        run_day(2026, 6, 21); CHECK_EQ_INT(g_nfire, 0);
    }
    set_tz("UTC0");
}

TEST(t_dst)
{
    set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"08:00\"}]," LOGDO "}"));
    run_day(2026, 3, 29);     // spring forward (day has 23 h)
    CHECK_EQ_INT(g_nfire, 1); if (g_nfire) CHECK_EQ_INT(g_fire_min[0], 8 * 60);
    run_day(2026, 10, 25);    // fall back (25 h)
    CHECK_EQ_INT(g_nfire, 1); if (g_nfire) CHECK_EQ_INT(g_fire_min[0], 8 * 60);
    // 02:30 does not exist on the spring day: must not fire twice or crash; next day normal
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"02:30\"}]," LOGDO "}"));
    run_day(2026, 3, 29);
    CHECK(g_nfire <= 1);
    run_day(2026, 3, 30);
    CHECK_EQ_INT(g_nfire, 1);
    // 02:30 exists twice on the fall day: at most 2, at least 1
    run_day(2026, 10, 25);
    CHECK(g_nfire >= 1 && g_nfire <= 2);
    set_tz("UTC0");
}

int main(void)
{
    RUN(t_at_hhmm_days);
    RUN(t_unset_clock_no_fire);
    RUN(t_cond_window_midnight);
    RUN(t_sun_reference);
    RUN(t_sun_unknown_location_and_polar);
    RUN(t_dst);
    return finish("test_time");
}
