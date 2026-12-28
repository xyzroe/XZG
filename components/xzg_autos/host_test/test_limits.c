// test_limits.c - per-rule rate limit, global action cap, loop guard (ORIGIN_AUTO), rule chaining depth.
#include "harness.h"

#define R(body) "{\"v\":1,\"rules\":[" body "]}"
#define LOGDO "\"do\":[{\"a\":\"log\",\"text\":\"fired\"}]"

TEST(t_rate_limit)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}]," LOGDO "}"));
    for (int i = 0; i < 11; i++) { ev_sys(AU_K_BOOT, NULL); advance(900); }   // 11 events in < 10 s
    CHECK_EQ_INT(count_res(1, "ok"), 10);
    CHECK(count_res(1, "rate") >= 1);
    CHECK(has_log(1, "rate"));
    CHECK_EQ_INT(count_rule("save_en", 1), 0);                               // not persisted
    char out[256]; autos_engine_status_json(out, sizeof out);
    CHECK(strstr(out, "\"res\":\"rate\"") != NULL);
    advance(30000); ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 10);                                     // still off inside 60 s
    advance(35000); ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 11);                                     // back after 60 s
}

TEST(t_rate_limit_window)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}]," LOGDO "}"));
    for (int i = 0; i < 30; i++) { ev_sys(AU_K_BOOT, NULL); advance(1100); }   // ~9 per 10 s: never limited
    CHECK_EQ_INT(count_res(1, "ok"), 30);
    CHECK_EQ_INT(count_res(1, "rate"), 0);
}

TEST(t_global_cap)
{
    char js[2048]; int k = snprintf(js, sizeof js, "{\"v\":1,\"rules\":[");
    for (int r = 1; r <= 3; r++) {
        k += snprintf(js + k, sizeof js - k, "%s{\"id\":%d,\"when\":[{\"t\":\"boot\"}],\"do\":[", r > 1 ? "," : "", r);
        for (int a = 0; a < 8; a++)
            k += snprintf(js + k, sizeof js - k, "%s{\"a\":\"zb\",\"dev\":\"0x00124b000000000%d\",\"set\":{\"n\":%d}}", a ? "," : "", r, a);
        k += snprintf(js + k, sizeof js - k, "]}");
    }
    snprintf(js + k, sizeof js - k, "]}");
    LOAD(js);
    uint32_t d0 = autos_engine_drops();
    ev_sys(AU_K_BOOT, NULL);                       // 24 actions in the same second
    advance(500);
    CHECK(count("zb_set") <= 20);
    CHECK(count("zb_set") >= 16);
    CHECK(autos_engine_drops() - d0 >= 4);
    advance(2000); clear_rec();
    ev_sys(AU_K_BOOT, NULL);                       // next second: allowed again
    CHECK(count("zb_set") >= 16);
}

TEST(t_loop_guard)
{
    // rule 1 sets D1.state from a D1.state change; rule 2 just watches it
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"state\"}],"
           "\"do\":[{\"a\":\"zb\",\"dev\":\"0x00124b0000000001\",\"set\":{\"state\":\"ON\"}}]},"
           "{\"id\":2,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"state\"}]," LOGDO "}"));
    ev_zb(D1, "state", "\"OFF\"", "\"ON\"", 0);
    CHECK_EQ_INT(count_res(1, "ok"), 1); CHECK_EQ_INT(count("zb_set"), 1);
    advance(300);
    ev_zb(D1, "state", "\"ON\"", "\"OFF\"", AU_F_ORIGIN_AUTO);   // echo of our own set
    CHECK_EQ_INT(count_res(1, "ok"), 1);                         // does not re-fire the rule that caused it
    CHECK_EQ_INT(count("zb_set"), 1);
    CHECK_EQ_INT(count_res(2, "ok"), 2);                         // other rules still see it
    // a real user change later fires again
    advance(5000);
    ev_zb(D1, "state", "\"OFF\"", "\"ON\"", 0);
    CHECK_EQ_INT(count_res(1, "ok"), 2);
}

TEST(t_chain_depth)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"r1\"}]},"
           "{\"id\":2,\"when\":[{\"t\":\"rule\",\"id\":1}],\"do\":[{\"a\":\"log\",\"text\":\"r2\"}]},"
           "{\"id\":3,\"when\":[{\"t\":\"rule\",\"id\":2}],\"do\":[{\"a\":\"log\",\"text\":\"r3\"}]},"
           "{\"id\":4,\"when\":[{\"t\":\"rule\",\"id\":3}],\"do\":[{\"a\":\"log\",\"text\":\"r4\"}]}"));
    ev_sys(AU_K_BOOT, NULL);
    advance(2000);
    CHECK_EQ_INT(count_res(1, "ok"), 1);
    CHECK_EQ_INT(count_res(2, "ok"), 1);   // depth 1
    CHECK_EQ_INT(count_res(3, "ok"), 1);   // depth 2
    CHECK_EQ_INT(count_res(4, "ok"), 0);   // depth 3: cut
    // a rule ending with "cond" does not chain
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"mqtt_up\",\"up\":false}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"rule\",\"id\":1}]," LOGDO "}"));
    clear_rec(); ev_sys(AU_K_BOOT, NULL); advance(2000);
    CHECK_EQ_INT(count_res(2, "ok"), 0);
    // chaining fires after the wait finishes
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":3}]},"
           "{\"id\":2,\"when\":[{\"t\":\"rule\",\"id\":1}]," LOGDO "}"));
    clear_rec(); ev_sys(AU_K_BOOT, NULL); advance(1000);
    CHECK_EQ_INT(count_res(2, "ok"), 0);
    advance(4000);
    CHECK_EQ_INT(count_res(2, "ok"), 1);
}

TEST(t_self_chain_bounded)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"},{\"t\":\"rule\",\"id\":1}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"rule\",\"id\":3}]," LOGDO "},{\"id\":3,\"when\":[{\"t\":\"rule\",\"id\":2},{\"t\":\"boot\"}]," LOGDO "}"));
    ev_sys(AU_K_BOOT, NULL);
    advance(5000);
    CHECK(count_res(1, "ok") <= 3);
    CHECK(count_res(2, "ok") + count_res(3, "ok") <= 4);
}

int main(void)
{
    set_tz("UTC0");
    RUN(t_rate_limit);
    RUN(t_rate_limit_window);
    RUN(t_global_cap);
    RUN(t_loop_guard);
    RUN(t_chain_depth);
    RUN(t_self_chain_bounded);
    return finish("test_limits");
}
