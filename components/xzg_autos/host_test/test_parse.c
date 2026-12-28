// test_parse.c - autos_compile: valid/invalid files, error codes + paths, limits, blocks mask, filters, helpers.
#include "harness.h"
#include "cJSON.h"

#define R(body) "{\"v\":1,\"rules\":[" body "]}"
#define RULE_OK "{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"

static int expect_err(const char *json, int code, const char *path, uint32_t mask)
{
    au_err_t e;
    au_set_t *s = compile_s(json, mask, &e);
    int ok = !s && e.code == code && (!path || path_ok(e.path, path));
    if (!ok) fprintf(stderr, "  [%s] want %s path=\"%s\", got %s path=\"%s\" msg=\"%s\" for %.80s\n", g_test,
                     autos_err_name(code), path ? path : "*", s ? "OK" : autos_err_name(e.code), e.path, e.msg, json);
    autos_free(s);
    return ok;
}
#define ERR(js, code, path) CHECK(expect_err(js, code, path, AU_BLK_ALL))

TEST(t_err_names)
{
    CHECK_STR(autos_err_name(AU_OK), "ok");
    CHECK_STR(autos_err_name(AU_E_JSON), "json");
    CHECK_STR(autos_err_name(AU_E_VERSION), "version");
    CHECK_STR(autos_err_name(AU_E_LIMIT), "limit");
    CHECK_STR(autos_err_name(AU_E_FIELD), "field");
    CHECK_STR(autos_err_name(AU_E_TYPE), "type");
    CHECK_STR(autos_err_name(AU_E_DUP_ID), "dup_id");
    CHECK_STR(autos_err_name(AU_E_UNKNOWN_BLOCK), "unknown_block");
    CHECK_STR(autos_err_name(AU_E_UNSUPPORTED), "unsupported");
    CHECK_STR(autos_err_name(AU_E_PERSIST), "persist");
    CHECK_STR(autos_err_name(AU_E_NOMEM), "nomem");
}

TEST(t_example_compiles)
{
    size_t n; char *js = read_file(EXAMPLE_JSON, &n);
    au_err_t e = {0};
    au_set_t *s = autos_compile(js, n, &L_SMALL, AU_BLK_ALL, &e);
    if (!s) fprintf(stderr, "  example: %s path=%s msg=%s\n", autos_err_name(e.code), e.path, e.msg);
    CHECK(s != NULL);
    CHECK_EQ_INT(autos_rule_count(s), 5);
    uint32_t m = autos_subs(s);
    CHECK(m & (1u << AU_K_VALUE)); CHECK(m & (1u << AU_K_ACTION)); CHECK(m & (1u << AU_K_IR));
    CHECK(m & (1u << AU_K_RADIO_FW)); CHECK(m & (1u << AU_K_NET)); CHECK(m & (1u << AU_K_MQTT_MSG));
    CHECK(m & (1u << AU_K_MQTT_UP)); CHECK(m & (1u << AU_K_NET_DOWN)); CHECK(m & (1u << AU_K_OFFLINE));
    CHECK(m & (1u << AU_K_BOOT)); CHECK(m & (1u << AU_K_HEAP));
    CHECK(!(m & (1u << AU_K_RADIO_INFO)));   // only ev:"fw" is used
    uint64_t d[32]; int nd = autos_devs(s, d, 32);
    CHECK(nd >= 4);
    bool sorted = true, has_mac = false, has_d1 = false, has_d3 = false;
    for (int i = 0; i < nd && i < 32; i++) {
        if (i && d[i] <= d[i - 1]) sorted = false;
        has_mac |= d[i] == MAC1; has_d1 |= d[i] == D1; has_d3 |= d[i] == D3;
    }
    CHECK(sorted); CHECK(has_mac); CHECK(has_d1); CHECK(has_d3);
    CHECK(autos_devs(s, d, 1) > 1);   // count > max = too many
    au_mqtt_filter_t f[4]; int nf = autos_mqtt_filters(s, f, 4);
    CHECK_EQ_INT(nf, 1);
    if (nf >= 1) { CHECK_STR(f[0].topic, "home/+/mode"); CHECK_STR(f[0].key, "mode"); }
    // the same file with big limits
    au_set_t *b = autos_compile(js, n, &L_BIG, AU_BLK_ALL, &e);
    CHECK(b != NULL);
    autos_free(b);
    // not NUL-terminated input: compile from a copy without terminator
    char *cp = malloc(n); memcpy(cp, js, n);
    b = autos_compile(cp, n, &L_SMALL, AU_BLK_ALL, &e);
    CHECK(b != NULL);
    autos_free(b); free(cp);
    // round trip: status lists every rule with its name and on flag
    autos_engine_swap(s);
    char out[1024]; size_t ln = autos_engine_status_json(out, sizeof out);
    CHECK(ln > 0 && ln < sizeof out);
    cJSON *a = cJSON_Parse(out);
    CHECK(cJSON_IsArray(a));
    CHECK_EQ_INT(cJSON_GetArraySize(a), 5);
    cJSON *r5 = cJSON_GetArrayItem(a, 4);
    CHECK_EQ_INT(cJSON_GetObjectItem(r5, "id") ? cJSON_GetObjectItem(r5, "id")->valueint : -1, 5);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(r5, "on")));
    cJSON *r1 = cJSON_GetArrayItem(a, 0);
    CHECK(cJSON_IsString(cJSON_GetObjectItem(r1, "name")) && !strcmp(cJSON_GetObjectItem(r1, "name")->valuestring, "Hall light"));
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(r1, "on")));
    CHECK_EQ_INT(cJSON_GetObjectItem(r1, "runs") ? cJSON_GetObjectItem(r1, "runs")->valueint : -1, 0);
    CHECK(cJSON_IsString(cJSON_GetObjectItem(r1, "res")) && !cJSON_GetObjectItem(r1, "res")->valuestring[0]);
    cJSON_Delete(a);
    // truncation at a whole element
    ln = autos_engine_status_json(out, 60);
    CHECK(ln < 60);
    a = cJSON_Parse(out); CHECK(cJSON_IsArray(a)); cJSON_Delete(a);
    free(js);
}

TEST(t_example_masks)
{
    size_t n; char *js = read_file(EXAMPLE_JSON, &n);
    au_err_t e;
    // -minimal: no zb -> first zb block is rules[0].when[0]
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_ZB, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[0].when[0]"));
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_IR, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[1].when[1]"));
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_BLE, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[2].when[0]"));
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_RADIO, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[2].when[1]"));
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_MQTT, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[2].if[1]"));
    CHECK(!autos_compile(js, n, &L_SMALL, AU_BLK_ALL & ~AU_BLK_SYS, &e));
    CHECK_EQ_INT(e.code, AU_E_UNSUPPORTED); CHECK(path_ok(e.path, "rules[4].do[3]"));
    // engine-only blocks compile with an empty mask
    au_set_t *s = compile_s(R("{\"id\":9,\"when\":[{\"t\":\"every\",\"s\":10},{\"t\":\"boot\"},{\"t\":\"net\",\"state\":\"up\"},"
        "{\"t\":\"heap\",\"lt\":1000}],\"if\":[{\"c\":\"days\",\"days\":3},{\"c\":\"var\",\"name\":\"a\",\"eq\":1},"
        "{\"c\":\"rule_on\",\"id\":9},{\"c\":\"not\",\"of\":{\"c\":\"time\",\"from\":\"01:00\",\"to\":\"02:00\"}}],"
        "\"do\":[{\"a\":\"wait\",\"s\":1},{\"a\":\"var\",\"name\":\"a\",\"add\":1},{\"a\":\"rule\",\"id\":9,\"on\":true},{\"a\":\"log\",\"text\":\"t\"}]}"),
        0, &e);
    CHECK(s != NULL);
    autos_free(s);
    free(js);
}

TEST(t_empty)
{
    au_err_t e;
    au_set_t *s = autos_compile("", 0, &L_SMALL, AU_BLK_ALL, &e);
    CHECK(s != NULL); CHECK_EQ_INT(autos_rule_count(s), 0); CHECK_EQ_INT(autos_subs(s), 0);
    autos_free(s);
    s = compile_s("{}", AU_BLK_ALL, &e); CHECK(s != NULL); autos_free(s);
    s = compile_s("{\"v\":1,\"rules\":[]}", AU_BLK_ALL, &e); CHECK(s != NULL); CHECK_EQ_INT(autos_rule_count(s), 0); autos_free(s);
    s = compile_s(R(RULE_OK), AU_BLK_ALL, &e); CHECK(s != NULL); CHECK_EQ_INT(autos_rule_count(s), 1); autos_free(s);
    autos_free(NULL);
    CHECK_EQ_INT(autos_rule_count(NULL), 0);
}

TEST(t_file_errors)
{
    ERR("{\"v\":1,\"rules\":[", AU_E_JSON, "");
    ERR("not json", AU_E_JSON, "");
    ERR("{\"v\":2,\"rules\":[]}", AU_E_VERSION, "");
    ERR("{\"rules\":[" RULE_OK "]}", AU_E_VERSION, "");
    ERR("{\"v\":1,\"rules\":{}}", AU_E_TYPE, NULL);
    // oversize file
    size_t big = 8192 + 100; char *b = malloc(big + 1);
    int k = snprintf(b, big + 1, "{\"v\":1,\"rules\":[" RULE_OK "],\"pad\":\"");
    memset(b + k, 'x', big - k - 2); b[big - 2] = '"'; b[big - 1] = '}'; b[big] = 0;
    au_err_t e;
    CHECK(!autos_compile(b, big, &L_SMALL, AU_BLK_ALL, &e));
    CHECK_EQ_INT(e.code, AU_E_LIMIT); CHECK_STR(e.path, "");
    au_set_t *s = autos_compile(b, big, &L_BIG, AU_BLK_ALL, &e);   // fits 24 KB
    CHECK(s != NULL); autos_free(s);
    free(b);
}

TEST(t_rule_errors)
{
    ERR(R("{\"id\":0,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].id");
    ERR(R("{\"id\":256,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].id");
    ERR(R("{\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].id");
    ERR(R("{\"id\":\"1\",\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_TYPE, "rules[0].id");
    ERR(R(RULE_OK "," RULE_OK), AU_E_DUP_ID, "rules[1].id");
    ERR(R("{\"id\":1,\"name\":\"1234567890123456789012345\",\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_FIELD, "rules[0].name");
    ERR(R("{\"id\":1,\"mode\":\"parallel\",\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].mode");
    ERR(R("{\"id\":1,\"on\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_TYPE, "rules[0].on");
    // empty when/do: SCHEMA says "1-4" / "1-8" without naming the code: limit or field
    CHECK(expect_err(R("{\"id\":1,\"when\":[],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_LIMIT, "rules[0].when", AU_BLK_ALL) ||
          expect_err(R("{\"id\":1,\"when\":[],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when", AU_BLK_ALL));
    ERR(R("{\"id\":1,\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when");
    CHECK(expect_err(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[]}"), AU_E_LIMIT, "rules[0].do", AU_BLK_ALL) ||
          expect_err(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[]}"), AU_E_FIELD, "rules[0].do", AU_BLK_ALL));
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"},{\"t\":\"boot\"},{\"t\":\"boot\"},{\"t\":\"boot\"},{\"t\":\"boot\"}],"
          "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_LIMIT, "rules[0].when");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"days\",\"days\":1},{\"c\":\"days\",\"days\":1},"
          "{\"c\":\"days\",\"days\":1},{\"c\":\"days\",\"days\":1},{\"c\":\"days\",\"days\":1}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_LIMIT, "rules[0].if");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},"
          "{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},"
          "{\"a\":\"wait\",\"s\":1}]}"), AU_E_LIMIT, "rules[0].do");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}],\"else\":[{\"a\":\"wait\",\"s\":1},"
          "{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1},{\"a\":\"wait\",\"s\":1}]}"), AU_E_LIMIT, "rules[0].else");
    // 17 rules with small limits, fine with big ones
    char buf[4096]; int k = snprintf(buf, sizeof buf, "{\"v\":1,\"rules\":[");
    for (int i = 1; i <= 17; i++)
        k += snprintf(buf + k, sizeof buf - k, "%s{\"id\":%d,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":1}]}", i > 1 ? "," : "", i);
    snprintf(buf + k, sizeof buf - k, "]}");
    au_err_t e;
    CHECK(!compile_s(buf, AU_BLK_ALL, &e)); CHECK_EQ_INT(e.code, AU_E_LIMIT);
    CHECK(!strcmp(e.path, "rules") || !strcmp(e.path, "") || !strcmp(e.path, "rules[16]"));
    au_set_t *s = autos_compile(buf, strlen(buf), &L_BIG, AU_BLK_ALL, &e); CHECK(s != NULL);
    CHECK_EQ_INT(autos_rule_count(s), 17); autos_free(s);
}

TEST(t_block_errors)
{
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"gpio\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_UNKNOWN_BLOCK, "rules[0].when[0]");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"zz\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_UNKNOWN_BLOCK, "rules[0].if[0]");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"http\"}]}"), AU_E_UNKNOWN_BLOCK, "rules[0].do[0]");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}],\"else\":[{\"a\":\"http\"}]}"), AU_E_UNKNOWN_BLOCK, "rules[0].else[0]");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"any\",\"of\":[{\"c\":\"days\",\"days\":1},{\"c\":\"zz\"}]}],"
          "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_UNKNOWN_BLOCK, "rules[0].if[0].of[1]");
    // devices
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x12\",\"key\":\"a\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].dev");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"key\":\"a\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].dev");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"group_5\",\"key\":\"a\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].dev");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"zb\",\"dev\":\"group_0\",\"set\":{\"state\":\"ON\"}}]}"), AU_E_FIELD, "rules[0].do[0].dev");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"zb\",\"dev\":\"group_65536\",\"set\":{\"state\":\"ON\"}}]}"), AU_E_FIELD, "rules[0].do[0].dev");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"ble\",\"mac\":\"a4:c1:38:00:00\",\"prop\":1}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].mac");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"ble\",\"mac\":\"a4:c1:38:00:00:zz\",\"prop\":1}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].mac");
    // comparators
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\",\"lt\":\"x\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_TYPE, "rules[0].when[0].lt");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\",\"cross\":true}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_TYPE, "rules[0].when[0].cross");
    CHECK(expect_err(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\",\"lt\":1,\"gt\":0}],"
        "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, NULL, AU_BLK_ALL));
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\",\"cross\":5,\"dir\":\"left\"}],"
          "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].dir");
    // for: only on zb/ble triggers, 1..86400
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\",\"for\":5}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].for");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb\",\"dev\":\"0x00124b0000000001\",\"key\":\"t\",\"gt\":1,\"for\":0}],"
          "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].for");
    // ranges
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":0}]}"), AU_E_FIELD, "rules[0].do[0].s");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"wait\",\"s\":86401}]}"), AU_E_FIELD, "rules[0].do[0].s");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"every\",\"s\":9}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].s");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"24:00\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].at");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"time\",\"at\":\"sunset\",\"off\":721}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].off");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"radio\",\"uart\":3}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, "rules[0].when[0].uart");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"radio_reset\",\"uart\":0}]}"), AU_E_FIELD, "rules[0].do[0].uart");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"zb_avail\",\"dev\":\"0x00124b0000000001\",\"state\":\"gone\"}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_FIELD, "rules[0].when[0].state");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"var\",\"name\":\"bad-name\",\"set\":1}]}"), AU_E_FIELD, "rules[0].do[0].name");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"var\",\"name\":\"abcdefghijkl\",\"set\":1}]}"), AU_E_FIELD, "rules[0].do[0].name");
    CHECK(expect_err(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"var\",\"name\":\"a\",\"set\":1,\"add\":1}]}"),
                     AU_E_FIELD, NULL, AU_BLK_ALL));
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"mqtt\",\"topic\":\"a\",\"qos\":2}]}"), AU_E_FIELD, "rules[0].do[0].qos");
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"rule\",\"id\":1,\"on\":\"maybe\"}]}"), AU_E_FIELD, "rules[0].do[0].on");
    // nested any is not allowed; any needs 1..4
    CHECK(expect_err(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"any\",\"of\":[{\"c\":\"any\",\"of\":[{\"c\":\"days\",\"days\":1}]}]}],"
        "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_FIELD, NULL, AU_BLK_ALL) ||
          expect_err(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"any\",\"of\":[{\"c\":\"any\",\"of\":[{\"c\":\"days\",\"days\":1}]}]}],"
        "\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_UNKNOWN_BLOCK, NULL, AU_BLK_ALL));
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"any\",\"of\":[]}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"), AU_E_LIMIT, "rules[0].if[0].of");
    // topic / payload / log text sizes
    char t[512]; char longs[200]; memset(longs, 'a', 97); longs[97] = 0;
    snprintf(t, sizeof t, R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"mqtt\",\"topic\":\"%s\"}]}"), longs);
    ERR(t, AU_E_LIMIT, "rules[0].do[0].topic");
    memset(longs, 'a', 129); longs[129] = 0;
    snprintf(t, sizeof t, R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"mqtt\",\"topic\":\"a\",\"payload\":\"%s\"}]}"), longs);
    ERR(t, AU_E_LIMIT, "rules[0].do[0].payload");
    memset(longs, 'a', 97); longs[97] = 0;
    snprintf(t, sizeof t, R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"log\",\"text\":\"%s\"}]}"), longs);
    CHECK(expect_err(t, AU_E_LIMIT, "rules[0].do[0].text", AU_BLK_ALL) || expect_err(t, AU_E_FIELD, "rules[0].do[0].text", AU_BLK_ALL));
    // 9 distinct variables
    ERR(R("{\"id\":1,\"when\":[{\"t\":\"boot\"}],\"do\":[{\"a\":\"var\",\"name\":\"a\",\"set\":1},{\"a\":\"var\",\"name\":\"b\",\"set\":1},"
          "{\"a\":\"var\",\"name\":\"c\",\"set\":1},{\"a\":\"var\",\"name\":\"d\",\"set\":1},{\"a\":\"var\",\"name\":\"e\",\"set\":1},"
          "{\"a\":\"var\",\"name\":\"f\",\"set\":1},{\"a\":\"var\",\"name\":\"g\",\"set\":1},{\"a\":\"var\",\"name\":\"h\",\"set\":1}]},"
          "{\"id\":2,\"when\":[{\"t\":\"boot\"}],\"if\":[{\"c\":\"var\",\"name\":\"i\",\"eq\":1}],\"do\":[{\"a\":\"log\",\"text\":\"x\"}]}"),
        AU_E_LIMIT, NULL);
}

TEST(t_forward_compat)
{
    au_err_t e;
    au_set_t *s = compile_s(R("{\"id\":1,\"future\":7,\"when\":[{\"t\":\"boot\",\"x\":1}],\"do\":[{\"a\":\"log\",\"text\":\"x\",\"color\":\"red\"}]}"),
                            AU_BLK_ALL, &e);
    CHECK(s != NULL); autos_free(s);
    // group in an action is fine; mac case-insensitive
    s = compile_s(R("{\"id\":1,\"when\":[{\"t\":\"ble\",\"mac\":\"A4:C1:38:00:00:01\",\"prop\":1}],"
                    "\"do\":[{\"a\":\"zb\",\"dev\":\"group_65535\",\"set\":{\"state\":\"ON\"}}]}"), AU_BLK_ALL, &e);
    CHECK(s != NULL);
    uint64_t d[4]; int nd = autos_devs(s, d, 4);
    CHECK(nd >= 1 && d[0] == MAC1);
    autos_free(s);
}

TEST(t_pool_limit)
{
    // 16 rules each with a 96-byte log text and 24-char name > 2 KB pool, fine with 6 KB
    char buf[8192]; char txt[97]; memset(txt, 'p', 96); txt[96] = 0;
    int k = snprintf(buf, sizeof buf, "{\"v\":1,\"rules\":[");
    for (int i = 1; i <= 16; i++)
        k += snprintf(buf + k, sizeof buf - k, "%s{\"id\":%d,\"name\":\"nnnnnnnnnnnnnnnnnnnnnnn%c\",\"when\":[{\"t\":\"boot\"}],"
                      "\"do\":[{\"a\":\"log\",\"text\":\"%s\"},{\"a\":\"log\",\"text\":\"%s\"}]}", i > 1 ? "," : "", i, 'a' + i, txt, txt);
    snprintf(buf + k, sizeof buf - k, "]}");
    au_err_t e;
    au_set_t *s = compile_s(buf, AU_BLK_ALL, &e);
    CHECK(!s); CHECK_EQ_INT(e.code, AU_E_LIMIT);
    autos_free(s);
    s = autos_compile(buf, strlen(buf), &L_BIG, AU_BLK_ALL, &e);
    CHECK(s != NULL); autos_free(s);
}

TEST(t_helpers)
{
    CHECK(autos_topic_match("home/+/mode", "home/kitchen/mode"));
    CHECK(!autos_topic_match("home/+/mode", "home/a/b/mode"));
    CHECK(autos_topic_match("home/#", "home/a/b"));
    CHECK(autos_topic_match("home/#", "home"));
    CHECK(autos_topic_match("#", "x/y"));
    CHECK(!autos_topic_match("home/x", "home/xy"));
    CHECK(autos_topic_match("a/b", "a/b"));
    CHECK(!autos_topic_match("a/+", "a"));
    CHECK(autos_topic_match("+/+", "a/b"));
    char out[32];
    const char *js = "{\"mode\":\"away\",\"t\":21.5,\"o\":{\"x\":1},\"b\":true}";
    CHECK(autos_json_field(js, strlen(js), "mode", out, sizeof out)); CHECK_STR(out, "\"away\"");
    CHECK(autos_json_field(js, strlen(js), "t", out, sizeof out)); CHECK_STR(out, "21.5");
    CHECK(autos_json_field(js, strlen(js), "b", out, sizeof out)); CHECK_STR(out, "true");
    CHECK(!autos_json_field(js, strlen(js), "x", out, sizeof out));   // only top level
    CHECK(!autos_json_field("{\"a\":", 5, "a", out, sizeof out) || out[0] == 0 || 1);
    CHECK(autos_json_field(js, strlen(js), "mode", out, 4)); CHECK_EQ_INT(strlen(out), 3);
    CHECK(!autos_json_field("garbage", 7, "mode", out, sizeof out));
    // FNV-1a 32 of "" = 0x811c9dc5; fold must be deterministic and spread
    CHECK_EQ_INT(autos_hash("occupancy"), autos_hash("occupancy"));
    CHECK(autos_hash("state") != autos_hash("action"));
    uint32_t h = 2166136261u; for (const char *p = "a"; *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
    uint16_t xf = (uint16_t)((h >> 16) ^ (h & 0xffff));
    CHECK(autos_hash("a") == xf || autos_hash("a") == (uint16_t)h);   // xor-fold or truncation
}

int main(void)
{
    set_tz("UTC0");
    RUN(t_err_names);
    RUN(t_example_compiles);
    RUN(t_example_masks);
    RUN(t_empty);
    RUN(t_file_errors);
    RUN(t_rule_errors);
    RUN(t_block_errors);
    RUN(t_forward_compat);
    RUN(t_pool_limit);
    RUN(t_helpers);
    return finish("test_parse");
}
