// Host test: hash, index and description parser (library/zb_fmt.c). Run with tests/zigbee/run.sh
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_lib.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool known_zzz(void *ctx, int kind, const char *name)
{
    (void)ctx;
    return kind != 1 || strcmp(name, "zzz") != 0;
}

// the example of docs/ZIGBEE_INTERFACES.md §3.1
static const char EX[] = "{\"s\":1,\"m\":\"_TZ3000_abc\",\"n\":\"TS011F\",\"d\":\"Tuya smart plug\",\"v\":\"Tuya\","
    "\"e\":[{\"ep\":1,\"x\":[\"switch\",\"power\",\"energy\"]},{\"ep\":2,\"x\":[\"switch\"]}],"
    "\"p\":[{\"ep\":1,\"n\":[\"status\",\"zzz\",\"powerOnStatus\"]},{\"ep\":2,\"n\":[\"zzz\",\"status\",\"zzz\"]}],"
    "\"a\":[{\"ep\":1,\"n\":[\"status\",\"powerOnStatus\"]}],"
    "\"b\":[{\"ep\":1,\"c\":[6,2820]},{\"ep\":2,\"c\":6}],"
    "\"r\":[{\"ep\":1,\"c\":2820,\"a\":1291,\"t\":33,\"min\":10,\"max\":300,\"ch\":5},{\"ep\":1,\"c\":6,\"a\":0,\"t\":16}],"
    "\"o\":{\"power\":{\"type\":\"sensor\",\"unit\":\"W\",\"class\":\"power\"},\"powerOnStatus\":{\"type\":\"select\",\"enum\":[\"off\",\"on\",\"previous\"]}}}";

int main(void)
{
    // hash: vectors from an independent FNV-1a implementation (Python)
    CHECK(zb_lib_hash("_TZ3000_abc", "TS011F") == 0x2730ea08u);
    CHECK(zb_lib_hash("LUMI", "lumi.sensor_ht") == 0xc305fb0du);
    CHECK(zb_lib_hash("_TZ3000_abc", "") == 0x5ca6c3bdu);
    CHECK(zb_lib_hash("", "TS0601") == 0xcb05dbaeu);
    CHECK(zb_lib_hash("IKEA of Sweden", "TRADFRI bulb E27 WS opal 1000lm") == 0x969e23eeu);
    CHECK(zb_lib_hash("_TZ3000_ABC", "TS011F") == 0x2730ea08u);     // manufacturer is lowercased
    CHECK(zb_lib_hash("_TZ3000_abc", "ts011f") != 0x2730ea08u);     // model is not
    CHECK(zb_lib_hash(NULL, NULL) == zb_lib_hash("", ""));

    char hs[9];
    uint32_t back = 1;
    zb_lib_hash_str(0x2730ea08u, hs);
    CHECK(strcmp(hs, "2730ea08") == 0);
    zb_lib_hash_str(0xffffffffu, hs);
    CHECK(strcmp(hs, "ffffffff") == 0);
    CHECK(zb_fmt_hash_parse("2730EA08", &back) == ZB_FMT_OK && back == 0x2730ea08u);
    CHECK(zb_fmt_hash_parse("2730ea0", &back) == ZB_FMT_E_ARG);
    CHECK(zb_fmt_hash_parse("2730ea0g", &back) == ZB_FMT_E_ARG);
    CHECK(zb_fmt_hash_parse(NULL, &back) == ZB_FMT_E_ARG);

    // lookup order: exact, manuf with any model, model with any manufacturer
    uint32_t cand[3] = {0, 0, 0};
    CHECK(zb_fmt_candidates("_TZ3000_abc", "TS011F", cand) == 3);
    CHECK(cand[0] == 0x2730ea08u && cand[1] == 0x5ca6c3bdu && cand[2] == zb_lib_hash("", "TS011F"));
    CHECK(zb_fmt_candidates("_TZ3000_abc", "", cand) == 1 && cand[0] == 0x5ca6c3bdu);
    CHECK(zb_fmt_candidates("", "TS0601", cand) == 1 && cand[0] == 0xcb05dbaeu);

    // description: §3.1 example
    int err = -1;
    zb_desc_t *d = zb_fmt_desc_parse(EX, strlen(EX), "_tz3000_ABC", "TS011F", &err);
    CHECK(d != NULL && err == ZB_FMT_OK);
    if (d)
    {
        CHECK(d->refs == 1 && d->hash == 0x2730ea08u);
        CHECK(strcmp(d->manuf, "_TZ3000_abc") == 0 && strcmp(d->model, "TS011F") == 0);
        CHECK(strcmp(d->text, "Tuya smart plug") == 0 && strcmp(d->vendor, "Tuya") == 0);
        CHECK(d->n_exp == 4 && d->exp[0].ep == 1 && strcmp(d->exp[0].name, "switch") == 0 && d->exp[3].ep == 2 && strcmp(d->exp[3].name, "switch") == 0);
        CHECK(d->n_prop == 6 && d->n_act == 2 && d->trunc == 0 && d->bad == 0);
        CHECK(zb_fmt_ref_find(d->prop, d->n_prop, 2, "status") != NULL);
        CHECK(zb_fmt_ref_find(d->prop, d->n_prop, 1, "status") != NULL && zb_fmt_ref_find(d->prop, d->n_prop, 2, "powerOnStatus") == NULL);
        CHECK(zb_fmt_ref_find(d->act, d->n_act, 1, "powerOnStatus") != NULL);
        CHECK(d->n_bind == 3 && d->bind[0].ep == 1 && d->bind[0].c == 6 && d->bind[1].c == 2820 && d->bind[2].ep == 2 && d->bind[2].c == 6);
        CHECK(d->n_rep == 2 && d->rep[0].c == 2820 && d->rep[0].a == 1291 && d->rep[0].t == 33 && d->rep[0].min == 10 && d->rep[0].max == 300 && d->rep[0].ch == 5);
        CHECK(d->rep[1].min == 0 && d->rep[1].max == 0xffff && d->rep[1].ch == 0);
        CHECK(d->options != NULL);
        if (d->options)
        {
            cJSON *pw = cJSON_GetObjectItemCaseSensitive(d->options, "power");
            CHECK(cJSON_IsObject(pw) && strcmp(cJSON_GetObjectItemCaseSensitive(pw, "type")->valuestring, "sensor") == 0);
            CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d->options, "powerOnStatus"), "enum")) == 3);
        }
        CHECK(zb_fmt_multi_ep(d));
        char key[48];
        CHECK(strcmp(zb_fmt_key(key, sizeof(key), "status", 2, true), "status_2") == 0);
        CHECK(strcmp(zb_fmt_key(key, sizeof(key), "status", 1, false), "status") == 0);
        char warn[64];
        CHECK(zb_fmt_unknown(d, 1, known_zzz, NULL, warn, sizeof(warn)) == 1 && strcmp(warn, "zzz") == 0);
        CHECK(zb_fmt_unknown(d, 0, known_zzz, NULL, warn, sizeof(warn)) == 0 && warn[0] == 0);
        CHECK(zb_fmt_unknown(d, 1, known_zzz, NULL, warn, 4) == 1);          // too small buffer: no overflow
        zb_fmt_desc_free(d);
    }

    // collision check
    CHECK(zb_fmt_desc_parse(EX, strlen(EX), "other", "TS011F", &err) == NULL && err == ZB_FMT_E_MISMATCH);
    CHECK(zb_fmt_desc_parse(EX, strlen(EX), "_TZ3000_abc", "TS011G", &err) == NULL && err == ZB_FMT_E_MISMATCH);
    CHECK(zb_fmt_desc_parse(EX, strlen(EX), NULL, NULL, &err) != NULL);          // nothing requested: accept
    zb_fmt_desc_free(zb_fmt_desc_parse(EX, strlen(EX), "", "", &err));

    // wildcards: no "n" = any model, no "m" = any manufacturer
    const char *many[] = {"{\"s\":1,\"m\":\"_TZ3000_abc\",\"p\":\"status\"}", "{\"s\":1,\"n\":\"TS0601\",\"e\":[\"switch\"]}"};
    d = zb_fmt_desc_parse(many[0], strlen(many[0]), "_TZ3000_ABC", "TS0601", &err);
    CHECK(d && err == ZB_FMT_OK && d->model[0] == 0 && strcmp(d->manuf, "_TZ3000_abc") == 0 && d->hash == 0x5ca6c3bdu);
    CHECK(d && d->n_prop == 1 && strcmp(d->prop[0].name, "status") == 0 && d->prop[0].ep == 1 && !d->multi);   // string instead of a list
    zb_fmt_desc_free(d);
    CHECK(zb_fmt_desc_parse(many[0], strlen(many[0]), "LUMI", "TS0601", &err) == NULL && err == ZB_FMT_E_MISMATCH);
    d = zb_fmt_desc_parse(many[1], strlen(many[1]), "whoever", "TS0601", &err);
    CHECK(d && err == ZB_FMT_OK && d->manuf[0] == 0 && d->hash == 0xcb05dbaeu && d->n_exp == 1);
    zb_fmt_desc_free(d);
    CHECK(zb_fmt_desc_parse(many[1], strlen(many[1]), "whoever", "TS0602", &err) == NULL && err == ZB_FMT_E_MISMATCH);
    CHECK(zb_fmt_desc_parse("{\"s\":1}", 7, "x", "y", &err) == NULL);                     // no m and no n

    // errors
    CHECK(zb_fmt_desc_parse("{\"s\":2,\"m\":\"a\",\"n\":\"b\"}", strlen("{\"s\":2,\"m\":\"a\",\"n\":\"b\"}"), "a", "b", &err) == NULL && err == ZB_FMT_E_SCHEMA);
    d = zb_fmt_desc_parse("{\"m\":\"x\",\"n\":\"y\"}", strlen("{\"m\":\"x\",\"n\":\"y\"}"), "a", "b", &err); // no "s" = v2: identity from the chain
    CHECK(d && !strcmp(d->manuf, "a") && !strcmp(d->model, "b"));
    if (d) zb_fmt_desc_free(d);
    CHECK(zb_fmt_desc_parse("{\"s\":1,\"m\":", 12, "a", "b", &err) == NULL && err == ZB_FMT_E_JSON);
    CHECK(zb_fmt_desc_parse(NULL, 0, "a", "b", &err) == NULL);
    CHECK(zb_fmt_desc_parse("", 0, "a", "b", &err) == NULL);

    // limits
    char big[8192] = "{\"s\":1,\"m\":\"a\",\"n\":\"b\",\"e\":[";
    for (int i = 0; i < 70; i++) { char one[16]; snprintf(one, sizeof(one), "%s\"x%d\"", i ? "," : "", i); strcat(big, one); }
    strcat(big, "],\"p\":[\"ok\",\"\",\"thisNameIsMuchLongerThanTheLimitOf30CharsX\",123],\"r\":[{\"c\":1,\"a\":2,\"t\":3},{\"a\":2,\"t\":3}],\"b\":[6,\"bad\",70000]}");
    d = zb_fmt_desc_parse(big, strlen(big), "a", "b", &err);
    CHECK(d && err == ZB_FMT_OK && d->n_exp == 64 && (d->trunc & 1));
    CHECK(d && d->n_prop == 1 && (d->bad & 1));                                   // empty and over-long names are dropped
    CHECK(d && d->n_rep == 1 && d->rep[0].c == 1 && (d->bad & 16));
    CHECK(d && d->n_bind == 1 && d->bind[0].c == 6 && (d->bad & 8));
    zb_fmt_desc_free(d);

    // index
    const char *idx = "{\"schema\":1,\"upstream\":\"d3a3898\",\"generated\":\"2026-12-12T00:00:00Z\",\"minFw\":\"20261212\","
                      "\"count\":4,\"h\":[\"ffffffff\",\"2730ea08\",\"2730EA08\",\"00000001\",\"bad\",5]}";
    int schema = 0, count = 0;
    uint32_t *arr = zb_fmt_index_load(idx, strlen(idx), &schema, &count);
    CHECK(arr && schema == 1 && count == 3);
    CHECK(arr && arr[0] == 1 && arr[1] == 0x2730ea08u && arr[2] == 0xffffffffu);
    CHECK(zb_fmt_index_test(arr, count, 0x2730ea08u) && zb_fmt_index_test(arr, count, 1) && zb_fmt_index_test(arr, count, 0xffffffffu));
    CHECK(!zb_fmt_index_test(arr, count, 2) && !zb_fmt_index_test(arr, count, 0x80000000u) && !zb_fmt_index_test(NULL, 0, 1));
    free(arr);
    arr = zb_fmt_index_load("{\"schema\":2,\"h\":[\"2730ea08\"]}", strlen("{\"schema\":2,\"h\":[\"2730ea08\"]}"), &schema, &count);
    CHECK(arr && schema == 2 && count == 1);
    free(arr);
    CHECK(zb_fmt_index_load("not json", 8, &schema, &count) == NULL);
    CHECK(zb_fmt_index_load("{\"schema\":1}", 12, &schema, &count) == NULL);
    CHECK(zb_fmt_index_load(NULL, 0, &schema, &count) == NULL);

    // v2 chain: root prefixes, manufacturer file, description without s/m/n
    CHECK(zb_lib_manuf_hash("") == 0x811c9dc5u && zb_lib_manuf_hash("SONOFF") == zb_lib_manuf_hash("sonoff"));
    CHECK(zb_lib_manuf_hash("sonoff") == 0xad838318u && zb_lib_text_hash("", 0) == 0x811c9dc5u);
    const char *rt = "{\"s\":2,\"u\":\"x\",\"g\":\"2026-12-12T08:43:47Z\",\"f\":\"20261212\",\"c\":3,\"n\":2,\"m\":\"ad8383811c9d\"}";
    arr = zb_fmt_root_load(rt, strlen(rt), &schema, &count);
    CHECK(arr && schema == 2 && count == 2 && arr[0] == 0x811c9d00u && arr[1] == 0xad838300u);
    CHECK(zb_fmt_root_test(arr, count, zb_lib_manuf_hash("SONOFF")) && zb_fmt_root_test(arr, count, zb_lib_manuf_hash("")));
    CHECK(!zb_fmt_root_test(arr, count, zb_lib_manuf_hash("MindY")) && !zb_fmt_root_test(NULL, 0, 1));
    free(arr);
    CHECK(zb_fmt_root_load("{\"s\":3,\"m\":\"ad8383\"}", 22, &schema, &count) == NULL && schema == 3);
    CHECK(zb_fmt_root_load("{\"s\":2,\"m\":\"ad838\"}", 21, &schema, &count) == NULL); // not a multiple of 6
    const char *mf = "{\"n\":\"SONOFF\",\"l\":{\"\":\"0000000a\",\"S60ZBTPF\":\"2b9de1ec\"}}";
    uint32_t ch = 0;
    CHECK(zb_fmt_manuf_find(mf, strlen(mf), "sonoff", "S60ZBTPF", &ch) == ZB_FMT_OK && ch == 0x2b9de1ecu);
    CHECK(zb_fmt_manuf_find(mf, strlen(mf), "SONOFF", "", &ch) == ZB_FMT_OK && ch == 10);
    CHECK(zb_fmt_manuf_find(mf, strlen(mf), "SONOFF", "s60zbtpf", &ch) == ZB_FMT_E_MISMATCH);   // model is case sensitive
    CHECK(zb_fmt_manuf_find(mf, strlen(mf), "IKEA", "S60ZBTPF", &ch) == ZB_FMT_E_MISMATCH);     // hash collision guard
    CHECK(zb_fmt_manuf_find("{", 1, "SONOFF", "", &ch) == ZB_FMT_E_JSON);
    const char *d2 = "{\"d\":\"Plug\",\"v\":\"sonoff\",\"e\":[{\"ep\":1,\"x\":[\"switch\"]}]}";
    int e2 = 0;
    d = zb_fmt_desc_parse(d2, strlen(d2), "SONOFF", "S60ZBTPF", &e2);
    CHECK(d && !strcmp(d->manuf, "SONOFF") && !strcmp(d->model, "S60ZBTPF") && d->hash == zb_lib_hash("SONOFF", "S60ZBTPF") && d->n_exp == 1);
    if (d) zb_fmt_desc_free(d);
    CHECK(zb_fmt_desc_parse(d2, strlen(d2), "", "", &e2) == NULL);                              // v2 needs the identity
    CHECK(zb_fmt_desc_parse("{\"s\":2,\"m\":\"A\"}", 17, "A", "", &e2) == NULL && e2 == ZB_FMT_E_SCHEMA);

    CHECK(zb_fmt_backoff_s(0) == 60 && zb_fmt_backoff_s(1) == 60 && zb_fmt_backoff_s(2) == 300 && zb_fmt_backoff_s(3) == 1800 && zb_fmt_backoff_s(99) == 1800);

    printf("test_fmt: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
