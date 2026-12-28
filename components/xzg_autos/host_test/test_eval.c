// test_eval.c - comparators, trigger OR, conditions AND/any/not, else, modes, wait, for, templates, actions.
#include "harness.h"

#define R(body) "{\"v\":1,\"rules\":[" body "]}"
#define ZBT(cmp) "{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\"" cmp "}"
#define LOGDO "\"do\":[{\"a\":\"log\",\"text\":\"fired\"}]"
#define RULE1(trig) R("{\"id\":1,\"when\":[" trig "]," LOGDO "}")

static int fires(const char *val, const char *old)
{
    int before = count_res(1, "ok");
    ev_zb(D1, "t", val, old, 0);
    return count_res(1, "ok") - before;
}

TEST(t_cmp_numeric)
{
    LOAD(RULE1(ZBT(",\"lt\":20")));
    CHECK_EQ_INT(fires("19.9", "25"), 1); CHECK_EQ_INT(fires("20", "19"), 0); CHECK_EQ_INT(fires("21", "20"), 0);
    LOAD(RULE1(ZBT(",\"le\":20")));
    CHECK_EQ_INT(fires("20", "21"), 1); CHECK_EQ_INT(fires("20.01", "21"), 0);
    LOAD(RULE1(ZBT(",\"gt\":20")));
    CHECK_EQ_INT(fires("20.5", "1"), 1); CHECK_EQ_INT(fires("20", "1"), 0); CHECK_EQ_INT(fires("-30", "1"), 0);
    LOAD(RULE1(ZBT(",\"ge\":-5")));
    CHECK_EQ_INT(fires("-5", "1"), 1); CHECK_EQ_INT(fires("-5.5", "1"), 0);
    LOAD(RULE1(ZBT(",\"eq\":21")));
    CHECK_EQ_INT(fires("21.0", "1"), 1); CHECK_EQ_INT(fires("21", "1"), 1); CHECK_EQ_INT(fires("21.1", "1"), 0);
    LOAD(RULE1(ZBT(",\"ne\":21")));
    CHECK_EQ_INT(fires("21.0", "1"), 0); CHECK_EQ_INT(fires("22", "1"), 1);
    // numeric comparator on a non-number value never matches
    LOAD(RULE1(ZBT(",\"lt\":20")));
    CHECK_EQ_INT(fires("\"low\"", "1"), 0);
}

TEST(t_cmp_string_bool)
{
    LOAD(RULE1(ZBT(",\"eq\":\"ON\"")));
    CHECK_EQ_INT(fires("\"ON\"", "\"OFF\""), 1); CHECK_EQ_INT(fires("\"OFF\"", "\"ON\""), 0); CHECK_EQ_INT(fires("\"on\"", "\"OFF\""), 0);
    LOAD(RULE1(ZBT(",\"ne\":\"ON\"")));
    CHECK_EQ_INT(fires("\"OFF\"", "\"ON\""), 1); CHECK_EQ_INT(fires("\"ON\"", "\"OFF\""), 0);
    LOAD(RULE1(ZBT(",\"eq\":true")));
    CHECK_EQ_INT(fires("true", "false"), 1); CHECK_EQ_INT(fires("false", "true"), 0);
    LOAD(RULE1(ZBT(",\"eq\":false")));
    CHECK_EQ_INT(fires("false", "true"), 1); CHECK_EQ_INT(fires("true", "false"), 0);
}

TEST(t_cmp_chg_cross)
{
    LOAD(RULE1(ZBT("")));                      // default chg
    CHECK_EQ_INT(fires("1", "0"), 1); CHECK_EQ_INT(fires("\"x\"", "\"y\""), 1);
    LOAD(RULE1(ZBT(",\"chg\":true")));
    CHECK_EQ_INT(fires("2", "1"), 1);
    LOAD(RULE1(ZBT(",\"cross\":25")));
    CHECK_EQ_INT(fires("26", "24"), 1); CHECK_EQ_INT(fires("24", "26"), 1);
    CHECK_EQ_INT(fires("27", "26"), 0); CHECK_EQ_INT(fires("23", "24"), 0);
    LOAD(RULE1(ZBT(",\"cross\":25,\"dir\":\"up\"")));
    CHECK_EQ_INT(fires("26", "24"), 1); CHECK_EQ_INT(fires("24", "26"), 0);
    LOAD(RULE1(ZBT(",\"cross\":25,\"dir\":\"down\"")));
    CHECK_EQ_INT(fires("26", "24"), 0); CHECK_EQ_INT(fires("24", "26"), 1);
}

TEST(t_trigger_match_fields)
{
    LOAD(RULE1(ZBT(",\"gt\":0")));
    int b = count_res(1, "ok");
    ev_zb(D2, "t", "5", "0", 0);        // other device
    ev_zb(D1, "u", "5", "0", 0);        // other key
    CHECK_EQ_INT(count_res(1, "ok") - b, 0);
    // trigger OR
    LOAD(R("{\"id\":1,\"when\":[" ZBT(",\"eq\":1") ",{\"t\":\"zb_action\",\"dev\":\"0x00124b0000000002\",\"eq\":\"single\"},"
           "{\"t\":\"boot\"}]," LOGDO "}"));
    b = count_res(1, "ok");
    ev_zb(D1, "t", "1", "0", 0); ev_zb_action(D2, "\"single\""); ev_zb_action(D2, "\"single\""); ev_zb_action(D2, "\"double\"");
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok") - b, 4);
    // disabled rule never fires
    LOAD(R("{\"id\":1,\"on\":false,\"when\":[{\"t\":\"boot\"}]," LOGDO "}"));
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 0);
    CHECK(autos_engine_enable(1, true));
    CHECK_EQ_INT(count_rule("save_en", 1), 1);
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 1);
    CHECK(!autos_engine_enable(77, true));
    CHECK(!autos_engine_run(77));
}

TEST(t_sys_triggers)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"net\",\"state\":\"down\"},{\"t\":\"mqtt_conn\",\"state\":\"up\"}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"zb_avail\",\"dev\":\"0x00124b0000000001\",\"state\":\"left\"},{\"t\":\"zb_net\"}]," LOGDO "}"));
    ev_sys(AU_K_NET_UP, NULL); ev_sys(AU_K_MQTT_DOWN, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 0);
    ev_sys(AU_K_NET_DOWN, NULL); ev_sys(AU_K_MQTT_UP, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 2);
    ev_zb_avail(D1, AU_K_JOINED); ev_zb_avail(D2, AU_K_LEFT);
    CHECK_EQ_INT(count_res(2, "ok"), 0);
    ev_zb_avail(D1, AU_K_LEFT);
    au_event_t e; mkev(&e, AU_SRC_ZB, AU_K_NET); strcpy(e.val, "\"up\""); autos_engine_event(&e);
    CHECK_EQ_INT(count_res(2, "ok"), 2);
}

TEST(t_heap_hysteresis)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"heap\",\"lt\":20000}]," LOGDO "}"));
    ev_sys(AU_K_HEAP, "30000"); CHECK_EQ_INT(count_res(1, "ok"), 0);
    ev_sys(AU_K_HEAP, "19000"); CHECK_EQ_INT(count_res(1, "ok"), 1);
    ev_sys(AU_K_HEAP, "18000"); CHECK_EQ_INT(count_res(1, "ok"), 1);   // still low: no refire
    ev_sys(AU_K_HEAP, "23000"); ev_sys(AU_K_HEAP, "19000");             // not re-armed (< lt+4096)
    CHECK_EQ_INT(count_res(1, "ok"), 1);
    ev_sys(AU_K_HEAP, "24096"); ev_sys(AU_K_HEAP, "19999");             // re-armed
    CHECK_EQ_INT(count_res(1, "ok"), 2);
}

TEST(t_ir_radio_mqtt_triggers)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"ir\",\"preset\":\"tv_power\"},{\"t\":\"ir\",\"proto\":\"NEC\",\"code\":\"0x20DF10EF\"}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"radio\",\"uart\":2,\"ev\":\"fw\"}]," LOGDO "},"
           "{\"id\":3,\"when\":[{\"t\":\"radio\"}]," LOGDO "},"
           "{\"id\":4,\"when\":[{\"t\":\"mqtt\",\"topic\":\"home/+/mode\",\"key\":\"mode\",\"eq\":\"away\"}]," LOGDO "},"
           "{\"id\":5,\"when\":[{\"t\":\"mqtt\",\"topic\":\"a/b\",\"gt\":5}]," LOGDO "}"));
    au_event_t e;
    mkev(&e, AU_SRC_IR, AU_K_IR); strcpy(e.key, "tv_power"); strcpy(e.val, "0x1"); strcpy(e.old, "SONY"); autos_engine_event(&e);
    mkev(&e, AU_SRC_IR, AU_K_IR); strcpy(e.val, "0x20df10ef"); strcpy(e.old, "NEC"); autos_engine_event(&e);   // case-insensitive
    mkev(&e, AU_SRC_IR, AU_K_IR); strcpy(e.val, "0x20DF10EE"); strcpy(e.old, "NEC"); autos_engine_event(&e);
    CHECK_EQ_INT(count_res(1, "ok"), 2);
    mkev(&e, AU_SRC_RADIO, AU_K_RADIO_FW); e.ep = 1; autos_engine_event(&e);
    mkev(&e, AU_SRC_RADIO, AU_K_RADIO_INFO); e.ep = 2; autos_engine_event(&e);
    CHECK_EQ_INT(count_res(2, "ok"), 0);
    CHECK_EQ_INT(count_res(3, "ok"), 1);   // uart 0 = any, ev default info
    mkev(&e, AU_SRC_RADIO, AU_K_RADIO_FW); e.ep = 2; autos_engine_event(&e);
    CHECK_EQ_INT(count_res(2, "ok"), 1);
    au_mqtt_filter_t f[4]; (void)f;
    // filter indexes follow autos_mqtt_filters order: build a set to read them
    au_err_t er; au_set_t *s = compile_s(R("{\"id\":4,\"when\":[{\"t\":\"mqtt\",\"topic\":\"home/+/mode\",\"key\":\"mode\",\"eq\":\"away\"}]," LOGDO "},"
           "{\"id\":5,\"when\":[{\"t\":\"mqtt\",\"topic\":\"a/b\",\"gt\":5}]," LOGDO "}"), AU_BLK_ALL, &er);
    CHECK(s != NULL);
    if (!s) return;
    int nf = autos_mqtt_filters(s, f, 4);
    CHECK_EQ_INT(nf, 2);
    int i_home = -1, i_ab = -1;
    for (int i = 0; i < nf && i < 4; i++) { if (!strcmp(f[i].topic, "home/+/mode")) i_home = i; if (!strcmp(f[i].topic, "a/b")) i_ab = i; }
    autos_free(s);
    clear_rec();
    mkev(&e, AU_SRC_MQTT, AU_K_MQTT_MSG); e.ep = (uint8_t)i_home; strcpy(e.key, "home/x/mode"); strcpy(e.val, "\"away\""); autos_engine_event(&e);
    mkev(&e, AU_SRC_MQTT, AU_K_MQTT_MSG); e.ep = (uint8_t)i_home; strcpy(e.key, "home/x/mode"); strcpy(e.val, "\"home\""); autos_engine_event(&e);
    CHECK_EQ_INT(count_res(4, "ok"), 1);
    mkev(&e, AU_SRC_MQTT, AU_K_MQTT_MSG); e.ep = (uint8_t)i_ab; strcpy(e.key, "a/b"); strcpy(e.val, "7"); autos_engine_event(&e);
    mkev(&e, AU_SRC_MQTT, AU_K_MQTT_MSG); e.ep = (uint8_t)i_ab; strcpy(e.key, "a/b"); strcpy(e.val, "3"); autos_engine_event(&e);
    CHECK_EQ_INT(count_res(5, "ok"), 1);
}

TEST(t_conditions_and_else)
{
    zb_put(D3, "illuminance", "20", 5);
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"zb\",\"dev\":\"0x00124b0000000003\",\"key\":\"illuminance\",\"lt\":30},"
           "{\"c\":\"mqtt_up\"}],\"do\":[{\"a\":\"log\",\"text\":\"yes\"}],\"else\":[{\"a\":\"log\",\"text\":\"no\"}]}"));
    ev_sys(AU_K_BOOT, NULL);
    CHECK(has_log(1, "yes")); CHECK_EQ_INT(count_res(1, "ok"), 1);
    clear_rec(); g_mqtt_up = false; ev_sys(AU_K_BOOT, NULL);              // AND: second fails
    CHECK(has_log(1, "no")); CHECK(!has_log(1, "yes"));
    CHECK_EQ_INT(count_res(1, "cond") + count_res(1, "ok"), 1);   // res after else: not fixed by SCHEMA ("cond" or "ok")
    clear_rec(); g_mqtt_up = true; zb_put(D3, "illuminance", "40", 5); ev_sys(AU_K_BOOT, NULL);
    CHECK(has_log(1, "no"));
    clear_rec(); g_nzb = 0; ev_sys(AU_K_BOOT, NULL);                       // missing value = false
    CHECK(has_log(1, "no"));
    // no else: result "cond", no action
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"mqtt_up\",\"up\":false}]," LOGDO "}"));
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "cond"), 1); CHECK(!has_log(1, "fired"));
    // run skips conditions
    CHECK(autos_engine_run(1));
    CHECK(has_log(1, "fired"));
}

TEST(t_any_not_var_ruleon)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"any\",\"of\":[{\"c\":\"var\",\"name\":\"m\",\"eq\":\"a\"},"
           "{\"c\":\"var\",\"name\":\"m\",\"eq\":\"b\"}]},{\"c\":\"not\",\"of\":{\"c\":\"rule_on\",\"id\":2}}]," LOGDO "},"
           "{\"id\":2,\"on\":false,\"when\":[{\"t\":\"net\",\"state\":\"up\"}],\"do\":[{\"a\":\"var\",\"name\":\"m\",\"set\":\"b\"}]},"
           "{\"id\":3,\"when\":[{\"t\":\"net\",\"state\":\"down\"}],\"do\":[{\"a\":\"var\",\"name\":\"m\",\"set\":\"c\"},"
           "{\"a\":\"rule\",\"id\":2,\"on\":\"toggle\"}]}"));
    ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(1, "cond"), 1);       // m unset
    CHECK(autos_engine_run(2));                                           // m = "b"
    ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(1, "ok"), 1);
    ev_sys(AU_K_NET_DOWN, NULL);                                          // m = "c", rule 2 on
    ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(1, "cond"), 2);
    CHECK(autos_engine_run(2));                                           // m = "b", but rule 2 on -> not fails
    ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(1, "cond"), 3);
    ev_sys(AU_K_NET_DOWN, NULL);                                          // toggle off again; m = c
    CHECK(autos_engine_run(2));
    ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(1, "ok"), 2);
    // var add
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"var\",\"name\":\"n\",\"add\":2.5}]},"
           "{\"id\":2,\"when\":[{\"t\":\"net\",\"state\":\"up\"}],\"if\":[{\"c\":\"var\",\"name\":\"n\",\"ge\":5}]," LOGDO "}"));
    ev_sys(AU_K_BOOT, NULL); ev_sys(AU_K_NET_UP, NULL); CHECK_EQ_INT(count_res(2, "cond"), 1);
    ev_sys(AU_K_BOOT, NULL); ev_sys(AU_K_NET_UP, NULL); CHECK_EQ_INT(count_res(2, "ok"), 1);
}

#define DA2 0x00124b00000000a2ull   // not touched by other tests (the engine keeps its availability cache across init)
TEST(t_ble_zb_online_conditions)
{
    ble_put(MAC1, 2, 1, 11.0f, 100);
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"ble\",\"mac\":\"a4:c1:38:00:00:01\",\"prop\":2,\"gt\":10,\"max_age\":600}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"zb_online\",\"dev\":\"0x00124b00000000a2\"}]," LOGDO "}"));
    zb_put(DA2, "state", "\"ON\"", 10);
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "ok"), 1); CHECK_EQ_INT(count_res(2, "ok"), 1);
    ble_put(MAC1, 2, 1, 11.0f, 700);                                      // too old
    ev_zb_avail(DA2, AU_K_OFFLINE);
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "cond"), 1); CHECK_EQ_INT(count_res(2, "cond"), 1);
    ev_zb_avail(DA2, AU_K_ONLINE);
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(2, "ok"), 2);
    // unknown device: online iff zb_get age < 3600
    LOAD(R("{\"id\":2,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"zb_online\",\"dev\":\"0x00124b0000000003\"}]," LOGDO "}"));
    zb_put(D3, "x", "1", 4000);
    clear_rec(); ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(2, "cond"), 1);
    zb_put(D3, "x", "1", 10);
    clear_rec(); ev_sys(AU_K_BOOT, NULL); CHECK_EQ_INT(count_res(2, "ok"), 1);
}

TEST(t_time_condition_unset_clock)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"time\",\"from\":\"00:00\",\"to\":\"23:59\"}]," LOGDO "},"
           "{\"id\":2,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"days\",\"days\":127}]," LOGDO "}"));
    g_epoch = 0; ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(count_res(1, "cond"), 1); CHECK_EQ_INT(count_res(2, "cond"), 1);
}

TEST(t_actions_templates)
{
    zb_put(D1, "x", "1", 1);
    LOAD(R("{\"id\":7,\"when\":[" ZBT("") "],\"do\":["
           "{\"a\":\"zb\",\"dev\":\"0x00124b0000000002\",\"set\":{\"state\":\"{{val}}\",\"b\":5}},"
           "{\"a\":\"zb\",\"dev\":\"group_5\",\"ep\":1,\"set\":{\"state\":\"TOGGLE\"}},"
           "{\"a\":\"mqtt\",\"topic\":\"~/alerts/x\",\"payload\":\"{\\\"v\\\":{{val}},\\\"o\\\":{{old}},\\\"k\\\":\\\"{{key}}\\\"}\",\"qos\":1,\"retain\":true},"
           "{\"a\":\"var\",\"name\":\"last\",\"set\":\"{{val}}\"},"
           "{\"a\":\"log\",\"text\":\"d={{dev}} v={{var.last}} u={{nope}}\"},"
           "{\"a\":\"ir\",\"preset\":\"soundbar_on\"},{\"a\":\"ir\",\"code\":{\"proto\":\"NEC\",\"code\":\"0x1\"}},"
           "{\"a\":\"ble\",\"cmd\":\"beep\",\"json\":{\"mac\":\"x\"}}]}"));
    ev_zb(D1, "t", "\"ON\"", "\"OFF\"", 0);
    const rec_t *r = nth("zb_set", 0);
    CHECK(r && r->dev == D2 && r->ep == 0);
    if (r) { CHECK(strstr(r->a, "\"state\":\"ON\"") != NULL); CHECK(strstr(r->a, "\"b\":5") != NULL); }
    r = nth("zb_set", 1);
    CHECK(r && r->dev == (0xFFFF000000000000ull | 5) && r->ep == 1);
    r = nth("mqtt_pub", 0);
    CHECK(r != NULL);
    if (r) { CHECK_STR(r->a, "xzg/alerts/x"); CHECK_STR(r->b, "{\"v\":ON,\"o\":OFF,\"k\":\"t\"}"); CHECK_EQ_INT(r->qos, 1); CHECK(r->retain); }
    CHECK(has_log(7, "d=0x00124b0000000001") || has_log(7, "d=0x00124B0000000001"));
    CHECK(has_log(7, "v=ON"));
    CHECK(has_log(7, "u={{nope}}"));
    r = nth("ir_cmd", 0); CHECK(r && !strcmp(r->a, "soundbar_on"));
    r = nth("ir_cmd", 1); CHECK(r && !strcmp(r->a, "send") && strstr(r->b, "\"proto\":\"NEC\""));
    r = nth("ble_cmd", 0); CHECK(r && !strcmp(r->a, "beep") && strstr(r->b, "\"mac\":\"x\""));
    CHECK(g_running_max >= 1); CHECK_EQ_INT(g_running, 0);   // RTC marker set while dispatching, cleared after
    // "~/" refused without a base: mqtt not published, result err
    g_mqtt_base = ""; clear_rec();
    ev_zb(D1, "t", "1", "0", 0);
    CHECK_EQ_INT(count("mqtt_pub"), 0);
    // radio_reset / restart reach the port
    LOAD(R("{\"id\":8,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"radio_reset\",\"uart\":2},{\"a\":\"restart\"}]}"));
    ev_sys(AU_K_BOOT, NULL);
    r = nth("radio_reset", 0); CHECK(r && r->ep == 2);
    CHECK_EQ_INT(count("restart"), 1);
}

TEST(t_null_port_member)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"ir\",\"preset\":\"x\"}]}"));
    g_port.ir_cmd = NULL;
    ev_sys(AU_K_BOOT, NULL);
    const rec_t *r = nth("state", 0);
    CHECK(r && !strncmp(r->a, "err:", 4));
    g_port.ir_cmd = f_ir_cmd;
}

#define WAITRULE(mode) R("{\"id\":1,\"mode\":\"" mode "\",\"when\":[{\"t\":\"boot\"}],\"do\":[" \
    "{\"a\":\"zb\",\"dev\":\"0x00124b0000000002\",\"set\":{\"state\":\"ON\"}},{\"a\":\"wait\",\"s\":10}," \
    "{\"a\":\"zb\",\"dev\":\"0x00124b0000000002\",\"set\":{\"state\":\"OFF\"}}]}")
static int n_off(void) { int n = 0; for (int i = 0; i < g_nrec; i++) n += !strcmp(g_rec[i].what, "zb_set") && strstr(g_rec[i].a, "OFF"); return n; }
static int n_on(void) { int n = 0; for (int i = 0; i < g_nrec; i++) n += !strcmp(g_rec[i].what, "zb_set") && strstr(g_rec[i].a, "\"ON\""); return n; }

TEST(t_wait)
{
    LOAD(WAITRULE("restart"));
    ev_sys(AU_K_BOOT, NULL);
    CHECK_EQ_INT(n_on(), 1); CHECK_EQ_INT(n_off(), 0);
    CHECK(autos_engine_tick(g_now) <= 1000);
    advance(9000); CHECK_EQ_INT(n_off(), 0);
    advance(1500); CHECK_EQ_INT(n_off(), 1);
    CHECK_EQ_INT(count_res(1, "ok"), 1);   // state after the run finished
}

TEST(t_mode_single)
{
    LOAD(WAITRULE("single"));
    ev_sys(AU_K_BOOT, NULL); advance(3000); ev_sys(AU_K_BOOT, NULL); advance(3000); ev_sys(AU_K_BOOT, NULL);
    advance(20000);
    CHECK_EQ_INT(n_on(), 1); CHECK_EQ_INT(n_off(), 1);
    ev_sys(AU_K_BOOT, NULL); advance(11000);
    CHECK_EQ_INT(n_on(), 2); CHECK_EQ_INT(n_off(), 2);
}

TEST(t_mode_restart)
{
    LOAD(WAITRULE("restart"));
    ev_sys(AU_K_BOOT, NULL); advance(5000); ev_sys(AU_K_BOOT, NULL);
    advance(6000); CHECK_EQ_INT(n_off(), 0);   // first run cancelled, second still waiting
    advance(5000); CHECK_EQ_INT(n_off(), 1);
    CHECK_EQ_INT(n_on(), 2);
    // default mode is restart
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":10},{\"a\":\"log\",\"text\":\"end\"}]}"));
    clear_rec(); ev_sys(AU_K_BOOT, NULL); advance(5000); ev_sys(AU_K_BOOT, NULL); advance(20000);
    int ends = 0; for (int i = 0; i < g_nrec; i++) ends += !strcmp(g_rec[i].what, "log") && strstr(g_rec[i].a, "end");
    CHECK_EQ_INT(ends, 1);
}

TEST(t_mode_queued)
{
    LOAD(WAITRULE("queued"));
    for (int i = 0; i < 4; i++) { ev_sys(AU_K_BOOT, NULL); advance(1000); }   // 1 running + 2 pending, 4th dropped
    advance(60000);
    CHECK_EQ_INT(n_on(), 3); CHECK_EQ_INT(n_off(), 3);
    // order: ON,OFF,ON,OFF,ON,OFF
    int k = 0; bool alt = true;
    for (int i = 0; i < g_nrec; i++) if (!strcmp(g_rec[i].what, "zb_set")) { bool on = strstr(g_rec[i].a, "\"ON\"") != NULL; if (on != (k % 2 == 0)) alt = false; k++; }
    CHECK(alt);
}

TEST(t_swap_cancels_wait)
{
    LOAD(WAITRULE("restart"));
    ev_sys(AU_K_BOOT, NULL); advance(2000);
    LOAD(WAITRULE("restart"));
    advance(20000);
    CHECK_EQ_INT(n_off(), 0);
    autos_engine_swap(NULL);                     // empty set: nothing runs any more
    ev_sys(AU_K_BOOT, NULL); advance(2000);
    CHECK_EQ_INT(n_on(), 0);
}

TEST(t_for)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"ble\",\"mac\":\"a4:c1:38:00:00:01\",\"prop\":1,\"gt\":8,\"for\":5}]," LOGDO "}"));
    ble_put(MAC1, 1, 1, 9.0f, 0);
    ev_ble(MAC1, 1, 1, "9", "7");
    CHECK_EQ_INT(count_res(1, "ok"), 0);
    advance(4000); CHECK_EQ_INT(count_res(1, "ok"), 0);
    advance(2000); CHECK_EQ_INT(count_res(1, "ok"), 1);
    advance(10000); CHECK_EQ_INT(count_res(1, "ok"), 1);   // fires once
    // cancelled by an opposite event
    ev_ble(MAC1, 1, 1, "7", "9"); ble_put(MAC1, 1, 1, 7.0f, 0);
    ev_ble(MAC1, 1, 1, "9", "7"); ble_put(MAC1, 1, 1, 9.0f, 0);
    advance(2000);
    ev_ble(MAC1, 1, 1, "7", "9"); ble_put(MAC1, 1, 1, 7.0f, 0);
    advance(10000);
    CHECK_EQ_INT(count_res(1, "ok"), 1);
    // getter disagrees at expiry -> no fire
    ev_ble(MAC1, 1, 1, "9", "7");
    ble_put(MAC1, 1, 1, 5.0f, 0);
    advance(7000);
    CHECK_EQ_INT(count_res(1, "ok"), 1);
    // zb for
    LOAD(R("{\"id\":2,\"when\":[" ZBT(",\"eq\":true,\"for\":3") "]," LOGDO "}"));
    zb_put(D1, "t", "true", 0);
    ev_zb(D1, "t", "true", "false", 0);
    advance(4000);
    CHECK_EQ_INT(count_res(2, "ok"), 1);
}

TEST(t_every)
{
    LOAD(R("{\"id\":1,\"when\":[{\"t\":\"every\",\"s\":10}]," LOGDO "}"));
    advance(9000); CHECK_EQ_INT(count_res(1, "ok"), 0);
    advance(1500); CHECK_EQ_INT(count_res(1, "ok"), 1);
    advance(30000); CHECK_EQ_INT(count_res(1, "ok"), 4);
}

TEST(t_status_counts)
{
    g_epoch = 1735412345;
    LOAD(R("{\"id\":3,\"name\":\"n\\\"q\",\"when\":[{\"t\":\"boot\"}]," LOGDO "}"));
    ev_sys(AU_K_BOOT, NULL); ev_sys(AU_K_BOOT, NULL);
    char out[256]; autos_engine_status_json(out, sizeof out);
    CHECK(strstr(out, "\"runs\":2") != NULL);
    CHECK(strstr(out, "\"res\":\"ok\"") != NULL);
    CHECK(strstr(out, "\"last\":17354123") != NULL);
    CHECK(strstr(out, "n\\\"q") != NULL);   // name escaped
    // runs survive a swap when the id stays
    LOAD(R("{\"id\":3,\"when\":[{\"t\":\"boot\"}]," LOGDO "}"));
    autos_engine_status_json(out, sizeof out);
    CHECK(strstr(out, "\"runs\":2") != NULL);
    g_epoch = 0;
}

int main(void)
{
    set_tz("UTC0");
    RUN(t_cmp_numeric);
    RUN(t_cmp_string_bool);
    RUN(t_cmp_chg_cross);
    RUN(t_trigger_match_fields);
    RUN(t_sys_triggers);
    RUN(t_heap_hysteresis);
    RUN(t_ir_radio_mqtt_triggers);
    RUN(t_conditions_and_else);
    RUN(t_any_not_var_ruleon);
    RUN(t_ble_zb_online_conditions);
    RUN(t_time_condition_unset_clock);
    RUN(t_actions_templates);
    RUN(t_null_port_member);
    RUN(t_wait);
    RUN(t_mode_single);
    RUN(t_mode_restart);
    RUN(t_mode_queued);
    RUN(t_swap_cancels_wait);
    RUN(t_for);
    RUN(t_every);
    RUN(t_status_counts);
    return finish("test_eval");
}
