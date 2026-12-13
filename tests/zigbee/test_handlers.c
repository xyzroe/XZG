// Host tests for line D (ZCL helpers, properties, actions, MQTT). Run: tests/zigbee/run.sh
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_handlers.h"
#include "zb_mqtt.h"
#include "zb_disc.h"
#include "../../components/xzg_zigbee/zcl/zb_zcl.h"

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

// ---------- mocks ----------
static uint8_t tx_buf[16][128];
static uint16_t tx_len[16], tx_cluster[16];
static uint8_t tx_ep[16];
static int tx_n;
static int mock_tx(const zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len)
{
    (void)d;
    if (tx_n < 16) { memcpy(tx_buf[tx_n], zcl, len); tx_len[tx_n] = len; tx_cluster[tx_n] = cluster; tx_ep[tx_n] = ep; tx_n++; }
    return 0;
}
static uint64_t disc_removed;
void zb_disc_remove(uint64_t ieee) { disc_removed = ieee; }

static cJSON *g_desc_opt;
static const cJSON *mock_desc_opt(const zb_device_t *d) { (void)d; return g_desc_opt; }

// ---------- helpers ----------
static zb_device_t *mkdev(int n_ep, const uint16_t *clusters, int nc)
{
    zb_device_t *d = calloc(1, sizeof(*d));
    d->ieee = 0x00124b0012345678ULL;
    d->lqi = 120;
    d->power_source = 3;
    d->n_ep = (uint8_t)n_ep;
    d->ep = calloc((size_t)n_ep, sizeof(zb_endpoint_t));
    for (int i = 0; i < n_ep; i++)
    {
        d->ep[i].ep = (uint8_t)(i + 1);
        d->ep[i].n_in = (uint8_t)nc;
        d->ep[i].in = (uint16_t *)clusters;
    }
    return d;
}
static void freedev(zb_device_t *d) { cJSON_Delete(d->state); cJSON_Delete(d->options); free(d->ep); free(d); }

static int hex(const char *s, uint8_t *out)
{
    int n = 0;
    while (s[0] && s[1])
    {
        if (s[0] == ' ') { s++; continue; }
        unsigned v;
        sscanf(s, "%2x", &v);
        out[n++] = (uint8_t)v;
        s += 2;
    }
    return n;
}

// run property `name` on frame `h` (hex) and return the state as compact JSON (static buffer)
static char g_js[512];
static const char *prop(zb_device_t *d, const char *name, uint16_t cluster, const char *h)
{
    uint8_t b[128];
    int n = hex(h, b);
    zb_prop_fn fn = zb_prop_find(name);
    if (!fn) return "NOFN";
    cJSON *st = cJSON_CreateObject();
    fn(d, 1, cluster, b, (uint16_t)n, st);
    char *s = cJSON_PrintUnformatted(st);
    snprintf(g_js, sizeof(g_js), "%s", s);
    free(s);
    cJSON_Delete(st);
    return g_js;
}
#define PROP_EQ(d, name, cl, h, exp) do { const char *_r = prop(d, name, cl, h); if (strcmp(_r, exp)) { g_fail++; printf("FAIL %d %s: got %s want %s\n", __LINE__, name, _r, exp); } else g_pass++; } while (0)

// run action name with JSON value, check last tx frame hex (tsn byte replaced by XX)
static char g_tx[300];
static const char *act(zb_device_t *d, const char *name, const char *key, const char *val)
{
    tx_n = 0;
    cJSON *values = cJSON_CreateObject();
    cJSON_AddItemToObject(values, key, cJSON_Parse(val));
    const char *list[] = { name, NULL };
    int r = zb_handlers_set(d, 0, values, list);
    cJSON_Delete(values);
    if (r <= 0 || tx_n == 0) { snprintf(g_tx, sizeof(g_tx), "ERR%d", r); return g_tx; }
    int o = 0, hdr = (tx_buf[0][0] & 0x04) ? 3 : 1; // tsn position
    for (int i = 0; i < tx_len[0]; i++)
        o += i == hdr ? snprintf(g_tx + o, sizeof(g_tx) - (size_t)o, "XX") : snprintf(g_tx + o, sizeof(g_tx) - (size_t)o, "%02x", tx_buf[0][i]);
    o += snprintf(g_tx + o, sizeof(g_tx) - (size_t)o, "@%04x/%u", tx_cluster[0], tx_ep[0]);
    return g_tx;
}
#define ACT_EQ(d, name, key, val, exp) do { const char *_r = act(d, name, key, val); if (strcmp(_r, exp)) { g_fail++; printf("FAIL %d %s(%s=%s): got %s want %s\n", __LINE__, name, key, val, _r, exp); } else g_pass++; } while (0)

// ---------- tests ----------
static void test_zcl(void)
{
    uint8_t b[64];
    zcl_frame_t f;
    int n = hex("18 05 0a 00 00 29 0a 09", b);
    CHECK(zcl_parse(b, (uint16_t)n, &f) && f.tsn == 5 && f.cmd == 0x0A && f.plen == 5);
    n = hex("1c 5f 11 07 0a 00", b);
    CHECK(zcl_parse(b, (uint16_t)n, &f) && f.manuf == 0x115F && f.tsn == 7 && f.cmd == 0x0A);
    CHECK(!zcl_parse(b, 2, &f));
    double v;
    uint8_t neg[2] = { 0x18, 0xFC }; // -1000
    CHECK(zcl_value_num(0x29, neg, 2, &v) && v == -1000);
    CHECK(zcl_value_num(0x23, (uint8_t[]){ 1, 2, 3, 4 }, 4, &v) && v == 0x04030201);
    CHECK(zcl_value_num(0x25, (uint8_t[]){ 1, 0, 0, 0, 0, 1 }, 6, &v) && v == 1099511627777.0);
    CHECK(!zcl_value_num(0x21, neg, 1, &v));
    CHECK(zcl_value_size(0x42, (uint8_t[]){ 3, 'a', 'b', 'c' }, 4) == 4);
    CHECK(zcl_value_size(0x42, (uint8_t[]){ 5, 'a' }, 2) == 0);
    char s[8];
    CHECK(zcl_value_str(0x42, (uint8_t[]){ 3, 'a', 'b', 'c' }, 4, s, sizeof(s)) && !strcmp(s, "abc"));
    n = zcl_build_cmd(b, sizeof(b), true, 0, 9, 0x01, NULL, 0);
    CHECK(n == 3 && b[0] == 0x01 && b[1] == 9 && b[2] == 1);
    n = zcl_build_write(b, sizeof(b), 0x115F, 3, 0xFF19, 0x10, (uint8_t[]){ 1 }, 1);
    CHECK(n == 9 && b[0] == 0x04 && b[1] == 0x5F && b[2] == 0x11 && b[4] == 0x02 && b[5] == 0x19 && b[6] == 0xFF && b[7] == 0x10 && b[8] == 1);
    n = zcl_build_read(b, sizeof(b), 0, 4, (uint16_t[]){ 4, 5 }, 2);
    CHECK(n == 7 && b[2] == 0 && b[3] == 4 && b[5] == 5);
}

static int g_cb_count;
static void count_cb(const zcl_attr_t *a, void *arg) { (void)arg; if (a->id == 1) g_cb_count++; }
static void test_zcl_readrsp(void)
{
    uint8_t b[64];
    zcl_frame_t f;
    int n = hex("18 01 01 00 00 86 01 00 00 20 07", b);
    zcl_parse(b, (uint16_t)n, &f);
    g_cb_count = 0;
    CHECK(zcl_foreach_attr(&f, count_cb, NULL) == 1 && g_cb_count == 1);
    n = hex("18 01 0a 00 00 42 05 61 62", b); // truncated string: stop
    zcl_parse(b, (uint16_t)n, &f);
    CHECK(zcl_foreach_attr(&f, count_cb, NULL) == 0);
}

static void test_props_common(void)
{
    static const uint16_t cl[] = { 0 };
    zb_device_t *d = mkdev(1, cl, 1);
    PROP_EQ(d, "status", 6, "18 01 0a 00 00 10 01", "{\"status\":\"on\"}");
    PROP_EQ(d, "status", 6, "18 01 01 00 00 00 10 00", "{\"status\":\"off\"}"); // read rsp
    PROP_EQ(d, "level", 8, "18 01 0a 00 00 20 fe", "{\"level\":254}");
    PROP_EQ(d, "temperature", 0x402, "18 01 0a 00 00 29 0a 09", "{\"temperature\":23.14}");
    PROP_EQ(d, "temperature", 0x402, "18 01 0a 00 00 29 18 fc", "{\"temperature\":-10}");
    PROP_EQ(d, "humidity", 0x405, "18 01 0a 00 00 21 a4 15", "{\"humidity\":55.4}");
    PROP_EQ(d, "pressure", 0x403, "18 01 0a 00 00 29 e3 03", "{\"pressure\":99.5}");
    PROP_EQ(d, "batteryPercentage", 1, "18 01 0a 21 00 20 c8", "{\"battery\":100}");
    PROP_EQ(d, "batteryPercentage", 1, "18 01 0a 21 00 20 64", "{\"battery\":50}");
    PROP_EQ(d, "batteryVoltage", 1, "18 01 0a 20 00 20 1d", "{\"battery\":33}");
    PROP_EQ(d, "occupancy", 0x406, "18 01 0a 00 00 18 01", "{\"occupancy\":true}");
    PROP_EQ(d, "occupancyTimeout", 0x406, "18 01 0a 10 00 21 3c 00", "{\"occupancyTimeout\":60}");
    PROP_EQ(d, "illuminance", 0x400, "18 01 0a 00 00 21 11 75", "{\"illuminance\":993}");
    PROP_EQ(d, "colorTemperature", 0x300, "18 01 0a 07 00 21 99 01", "{\"colorTemperature\":409}");
    PROP_EQ(d, "colorMode", 0x300, "18 01 0a 08 00 30 02", "{\"colorMode\":false}");
    PROP_EQ(d, "colorXY", 0x300, "18 01 0a 03 00 21 0d b0 04 00 21 8d 4c", "{\"color\":[255,0,0]}");
    PROP_EQ(d, "colorHS", 0x300, "18 01 0a 00 00 20 55 01 00 20 fe", "{\"color\":[0,255,2]}");
    PROP_EQ(d, "energy", 0x702, "18 01 0a 00 00 25 39 30 00 00 00 00", "{\"energy\":12345}");
    PROP_EQ(d, "voltage", 0xb04, "18 01 0a 05 05 21 e6 00", "{\"voltage\":230}");
    PROP_EQ(d, "current", 0xb04, "18 01 0a 08 05 21 2c 01", "{\"current\":300}");
    PROP_EQ(d, "power", 0xb04, "18 01 0a 0b 05 29 7b 00", "{\"power\":123}");
    PROP_EQ(d, "co2", 0x40d, "18 01 0a 00 00 39 6f 12 03 3a", "{\"co2\":500}");
    PROP_EQ(d, "coverPosition", 0x102, "18 01 0a 08 00 20 28", "{\"cover\":\"open\",\"position\":40}");
    PROP_EQ(d, "powerOnStatus", 6, "18 01 0a 03 40 30 ff", "{\"powerOnStatus\":\"previous\"}");
    PROP_EQ(d, "thermostat", 0x201, "18 01 0a 00 00 29 34 08 12 00 29 d0 07 1c 00 30 04", "{\"temperature\":21,\"targetTemperature\":20,\"systemMode\":\"heat\"}");
    PROP_EQ(d, "childLock", 0x204, "18 01 0a 01 00 30 01", "{\"childLock\":true}");
    PROP_EQ(d, "deviceTemperature", 2, "18 01 0a 00 00 29 1e 00", "{\"temperature\":30}");
    PROP_EQ(d, "analogInput", 0xc, "18 01 0a 55 00 39 00 00 c0 3f", "{\"analogInput\":1.5}");
    PROP_EQ(d, "powerFactor", 0xb04, "18 01 0a 10 05 28 5f", "{\"powerFactor\":0.95}");
    PROP_EQ(d, "pm25", 0x42a, "18 01 0a 00 00 39 00 00 20 41", "{\"pm25\":10}");
    PROP_EQ(d, "switchType", 7, "18 01 0a 00 00 30 01", "{\"switchType\":\"momentary\"}");
    // remote commands (client -> server, cluster specific)
    PROP_EQ(d, "statusAction", 6, "01 10 02", "{\"action\":\"toggle\"}");
    PROP_EQ(d, "levelAction", 8, "01 10 05 00 32", "{\"action\":\"moveLevelUp\",\"moveRate\":50}");
    PROP_EQ(d, "levelAction", 8, "01 10 07", "{\"action\":\"stopLevel\"}");
    PROP_EQ(d, "coverAction", 0x102, "01 10 01", "{\"action\":\"close\"}");
    PROP_EQ(d, "colorAction", 0x300, "01 10 0a 99 01 0a 00", "{\"action\":\"moveToColorTemperature\",\"colorTemperature\":409,\"moveTime\":10}");
    PROP_EQ(d, "scene", 5, "01 10 05 00 00 03", "{\"scene\":3}");
    // IAS zone status change notification (server -> client): alarm1 + battery low
    PROP_EQ(d, "iasContact", 0x500, "19 10 00 09 00 00 01 00 00", "{\"contact\":true,\"tamper\":false,\"batteryLow\":true}");
    PROP_EQ(d, "iasWaterLeak", 0x500, "18 10 0a 02 00 19 00 00", "{\"waterLeak\":false,\"tamper\":false,\"batteryLow\":false}");
    PROP_EQ(d, "iasOccupancy", 0x500, "19 10 00 01 00", "{\"occupancy\":true,\"tamper\":false,\"batteryLow\":false}");
    // options
    d->options = cJSON_Parse("{\"acPowerDivider\":10,\"battery\":{\"undivided\":true},\"humidityDivider\":10}");
    PROP_EQ(d, "power", 0xb04, "18 01 0a 0b 05 29 7b 00", "{\"power\":12.3}");
    PROP_EQ(d, "batteryPercentage", 1, "18 01 0a 21 00 20 5a", "{\"battery\":90}");
    PROP_EQ(d, "humidity", 0x405, "18 01 0a 00 00 21 2a 02", "{\"humidity\":55.4}");
    g_desc_opt = cJSON_Parse("{\"energyDivider\":1000}");
    PROP_EQ(d, "energy", 0x702, "18 01 0a 00 00 25 39 30 00 00 00 00", "{\"energy\":12.345}");
    cJSON_Delete(g_desc_opt);
    g_desc_opt = NULL;
    // wrong attribute/garbage -> nothing
    PROP_EQ(d, "status", 6, "18 01 0a 01 00 10 01", "{}");
    PROP_EQ(d, "temperature", 0x402, "18 01", "{}");
    CHECK(zb_prop_find("nope") == NULL);
    freedev(d);
}

// golden: real report of Aqara RTCGQ01LM (lumi.sensor_motion, nwk 2bb0) captured on S3 .80 2026-12-12 20:39:54
// MT< 4481 ...0604b02b0101...07 18670a00001801...: ZCL 18 67 0a 0000 18 01 (occupancy bitmap8 = 1)
static void test_lumi_motion_golden(void)
{
    zb_device_t dd = { .ieee = 0x00158d000122a8e8ULL, .nwk = 0x2bb0 }, *d = &dd;
    static const uint8_t zcl[] = { 0x18, 0x67, 0x0a, 0x00, 0x00, 0x18, 0x01 };
    const char *props[] = { "occupancy", "lumiData", NULL };
    uint64_t ie; char k[40];
    g_desc_opt = cJSON_Parse("{\"occupancyResetTimeout\":60}");
    zb_handlers_reset_due(1000, &ie, k, sizeof(k));
    CHECK(zb_handlers_reset_timeout_ms(d, "occupancy") == 60000);
    CHECK(zb_handlers_rx(d, 1, 0x0406, zcl, sizeof(zcl), props) == 1);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(d->state, "occupancy")));
    CHECK(zb_handlers_reset_due(60999, &ie, k, sizeof(k)) == 0);
    CHECK(zb_handlers_rx(d, 1, 0x0406, zcl, sizeof(zcl), props) == 0); // same value: deduped, but timer re-armed
    CHECK(zb_handlers_reset_due(61000, &ie, k, sizeof(k)) == 0);        // re-armed at 60999 -> due 120999
    CHECK(zb_handlers_reset_due(120999, &ie, k, sizeof(k)) == 1 && ie == d->ieee && !strcmp(k, "occupancy"));
    CHECK(zb_handlers_reset_apply(d, k));
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(d->state, "occupancy")));
    CHECK(!zb_handlers_reset_apply(d, k)); // already false
    CHECK(zb_handlers_rx(d, 1, 0x0406, zcl, sizeof(zcl), props) == 1); // next motion is a change again
    // restored from flash: still active -> armed by restore
    zb_handlers_reset_forget(d->ieee);
    zb_handlers_reset_restore(d);
    CHECK(zb_handlers_reset_due(200000, &ie, k, sizeof(k)) == 1 && !strcmp(k, "occupancy"));
    cJSON_Delete(g_desc_opt);
    g_desc_opt = cJSON_Parse("{}");
    CHECK(zb_handlers_reset_timeout_ms(d, "occupancy") == 0); // no option: no reset
    CHECK(zb_handlers_rx(d, 1, 0x0406, zcl, sizeof(zcl), props) == 0);
    CHECK(zb_handlers_reset_due(900000, &ie, k, sizeof(k)) == 0);
    cJSON_Delete(g_desc_opt);
    g_desc_opt = NULL;
    cJSON_Delete(d->state);
}

// generic option mechanism (homed): any "<property>ResetTimeout", per-endpoint "<option>_<ep>", device options win
static void test_generic_options(void)
{
    uint64_t ie; char k[40];
    const uint16_t cl[] = { 0x0500, 0x0B04 };
    zb_device_t *d = mkdev(2, cl, 2);
    // IAS vibration (homed ZoneStatus::resetValue) with a USER option only, multi-endpoint key vibration_2
    static const uint8_t ias[] = { 0x19, 0x05, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00 }; // zone status change, alarm1
    const char *pv[] = { "iasVibration", NULL };
    d->options = cJSON_Parse("{\"multiEp\":true,\"vibrationResetTimeout\":5,\"vibrationResetTimeout_1\":2}");
    zb_handlers_reset_due(0, &ie, k, sizeof(k));
    CHECK(zb_handlers_rx(d, 2, 0x0500, ias, sizeof(ias), pv) > 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(d->state, "vibration_2")));
    CHECK(zb_handlers_rx(d, 1, 0x0500, ias, sizeof(ias), pv) > 0);
    CHECK(zb_handlers_reset_timeout_ms(d, "vibration_1") == 2000 && zb_handlers_reset_timeout_ms(d, "vibration_2") == 5000);
    CHECK(zb_handlers_reset_due(2000, &ie, k, sizeof(k)) == 1 && !strcmp(k, "vibration_1") && zb_handlers_reset_apply(d, k));
    CHECK(zb_handlers_reset_due(4999, &ie, k, sizeof(k)) == 0);
    CHECK(zb_handlers_reset_due(5000, &ie, k, sizeof(k)) == 1 && !strcmp(k, "vibration_2") && zb_handlers_reset_apply(d, k));
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(d->state, "vibration_1")) && cJSON_IsFalse(cJSON_GetObjectItem(d->state, "vibration_2")));
    // lumiData property timeout resets its occupancy key; warning resets sirenMode to "stop"
    cJSON_Delete(d->options);
    d->options = cJSON_Parse("{\"lumiDataResetTimeout\":1,\"warningResetTimeout\":3}");
    CHECK(zb_handlers_reset_timeout_ms(d, "occupancy") == 1000 && zb_handlers_reset_timeout_ms(d, "sirenMode") == 3000);
    cJSON_AddStringToObject(d->state, "sirenMode", "fire");
    cJSON_AddTrueToObject(d->state, "strobe");
    zb_handlers_reset_restore(d);
    CHECK(zb_handlers_reset_due(9000, &ie, k, sizeof(k)) == 1 && zb_handlers_reset_apply(d, k));
    CHECK(zb_handlers_reset_due(9000, &ie, k, sizeof(k)) == 1 && zb_handlers_reset_apply(d, k));
    CHECK(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(d->state, "sirenMode")), "stop") && cJSON_IsFalse(cJSON_GetObjectItem(d->state, "strobe")));
    // golden: S60 plug style AC voltage report 0x0505 = 2301; description divider 10, user per-endpoint 100 wins
    static const uint8_t volt[] = { 0x18, 0x01, 0x0a, 0x05, 0x05, 0x21, 0xfd, 0x08 };
    const char *pe[] = { "voltage", NULL };
    cJSON_Delete(d->options);
    d->options = NULL;
    cJSON_Delete(d->state);
    d->state = NULL;
    g_desc_opt = cJSON_Parse("{\"acVoltageDivider\":10}");
    zb_handlers_rx(d, 1, 0x0B04, volt, sizeof(volt), pe);
    CHECK(cJSON_GetObjectItem(d->state, "voltage_1") && cJSON_GetObjectItem(d->state, "voltage_1")->valuedouble == 230.1);
    d->options = cJSON_Parse("{\"acVoltageDivider_1\":100}");
    zb_handlers_rx(d, 1, 0x0B04, volt, sizeof(volt), pe);
    CHECK(cJSON_GetObjectItem(d->state, "voltage_1")->valuedouble == 23.01);
    cJSON_Delete(g_desc_opt);
    g_desc_opt = NULL;
    zb_handlers_reset_forget(d->ieee);
    freedev(d);
}

static void test_props_tuya_lumi(void)
{
    static const uint16_t cl[] = { 0 };
    zb_device_t *d = mkdev(1, cl, 1);
    d->options = cJSON_Parse("{\"tuyaDataPoints\":{\"1\":{\"name\":\"status\",\"type\":\"bool\",\"action\":true},"
                             "\"2\":{\"name\":\"temperature\",\"type\":\"value\",\"divider\":10},"
                             "\"4\":{\"name\":\"mode\",\"type\":\"enum\",\"action\":true},"
                             "\"5\":{\"name\":\"target\",\"type\":\"value\",\"divider\":2,\"action\":true},"
                             "\"6\":{\"name\":\"electricity\",\"type\":\"raw\"}},"
                             "\"status\":{\"enum\":[\"off\",\"on\"]},\"mode\":{\"enum\":[\"auto\",\"manual\",\"eco\"]},\"target\":{\"max\":30}}");
    // cmd 0x02 report, seq 0x0010, dp1 bool on, dp2 value 235 (23.5), dp4 enum 2
    PROP_EQ(d, "tuyaDataPoints", 0xef00, "09 33 02 00 10 01 01 00 01 01 02 02 00 04 00 00 00 eb 04 04 00 01 02",
            "{\"status\":\"on\",\"temperature\":23.5,\"mode\":\"eco\"}");
    PROP_EQ(d, "tuyaDataPoints", 0xef00, "09 33 01 00 10 02 02 00 04 ff ff ff 9c", "{\"temperature\":-10}");
    PROP_EQ(d, "tuyaDataPoints", 0xef00, "09 33 01 00 10 06 00 00 08 08 fc 00 01 2c 00 00 64", "{\"voltage\":230,\"current\":0.3,\"power\":100}");
    PROP_EQ(d, "tuyaDataPoints", 0xef00, "09 33 01 00 10 09 01 00 01 01", "{}"); // unknown dp
    PROP_EQ(d, "tuyaDataPoints", 0xef00, "09 33 01 00 10 01 01 00 05 01", "{}"); // truncated
    PROP_EQ(d, "tuyaPowerOnStatus", 6, "18 01 0a 02 80 30 02", "{\"powerOnStatus\":\"previous\"}");
    PROP_EQ(d, "tuyaIndicatorMode", 6, "18 01 0a 01 80 30 01", "{\"indicatorMode\":\"default\"}");
    PROP_EQ(d, "tuyaSwitchType", 0xe001, "18 01 0a 30 d0 30 02", "{\"switchType\":\"momentary\"}");
    PROP_EQ(d, "tuyaButtonAction", 6, "19 01 fd 01", "{\"action\":\"doubleClick\"}");
    cJSON_Delete(d->options);
    d->options = NULL;
    // LUMI: basic attr 0xFF01 char string TLV: 01 21 (uint16) 0x0BB8=3000mV, 03 28 (int8) 25, 05 21 0x0003 -> outage 2
    strcpy(d->model, "lumi.weather");
    d->power_source = 3;
    PROP_EQ(d, "lumiData", 0, "1c 5f 11 01 0a 01 ff 42 0c 01 21 b8 0b 03 28 19 05 21 03 00 64 10 01",
            "{\"battery\":100,\"temperature\":25,\"outageCount\":2}");
    // 0xFCC0 attr 0x00F7 octet string: 0x95 float energy 1.5, 0x96 float 2305 -> 230.5V, 0x98 float 12.345 -> 12.35 W
    PROP_EQ(d, "lumiData", 0xfcc0, "1c 5f 11 01 0a f7 00 41 12 95 39 00 00 c0 3f 96 39 00 10 10 45 98 39 1f 85 45 41",
            "{\"energy\":1.5,\"voltage\":230.5,\"power\":12.35}");
    PROP_EQ(d, "lumiData", 0xfcc0, "1c 5f 11 01 0a 01 02 10 01", "{\"statusMemory\":true}");
    PROP_EQ(d, "lumiData", 6, "18 01 0a 00 00 10 01", "{}"); // wrong cluster
    PROP_EQ(d, "lumiButtonAction", 6, "18 01 0a 00 80 20 02", "{\"action\":\"doubleClick\"}");
    PROP_EQ(d, "lumiSwitchAction", 0x12, "18 01 0a 55 00 21 01 00", "{\"action\":\"singleClick\"}");
    PROP_EQ(d, "lumiSwitchAction", 0x12, "18 01 0a 55 00 21 ff 00", "{\"action\":\"release\"}");
    freedev(d);
}

static void test_actions(void)
{
    static const uint16_t cl[] = { 0, 6, 8, 0x300, 0x102, 0x201, 0x406, 0xef00 };
    zb_device_t *d = mkdev(1, cl, 8);
    ACT_EQ(d, "status", "status", "\"on\"", "01XX01@0006/1");
    ACT_EQ(d, "status", "status", "\"off\"", "01XX00@0006/1");
    ACT_EQ(d, "status", "status", "\"toggle\"", "01XX02@0006/1");
    ACT_EQ(d, "status", "status", "true", "01XX01@0006/1");
    ACT_EQ(d, "status", "status", "30", "01XX42002c010000@0006/1");
    ACT_EQ(d, "status", "status", "\"bad\"", "ERR0");
    ACT_EQ(d, "level", "level", "128", "01XX04800000@0008/1");
    ACT_EQ(d, "level", "level", "\"300\"", "01XX04fe0000@0008/1");
    ACT_EQ(d, "colorTemperature", "colorTemperature", "370", "01XX0a72010000@0300/1");
    ACT_EQ(d, "colorXY", "color", "[255,0,0]", "01XX07dba379540000@0300/1");
    ACT_EQ(d, "colorHS", "color", "[0,0,255]", "01XX06a9fe0000@0300/1");
    ACT_EQ(d, "colorXY", "color", "[1,2]", "ERR0");
    ACT_EQ(d, "coverStatus", "cover", "\"close\"", "01XX01@0102/1");
    ACT_EQ(d, "coverPosition", "position", "30", "01XX0546@0102/1");
    ACT_EQ(d, "thermostat", "targetTemperature", "21.5", "00XX021200296608@0201/1");
    ACT_EQ(d, "thermostat", "systemMode", "\"heat\"", "00XX021c003004@0201/1");
    ACT_EQ(d, "occupancyTimeout", "occupancyTimeout", "90", "00XX021000215a00@0406/1");
    ACT_EQ(d, "powerOnStatus", "powerOnStatus", "\"previous\"", "00XX02034030ff@0006/1");
    ACT_EQ(d, "childLock", "childLock", "true", "00XX0201003001@0204/1");
    ACT_EQ(d, "switchType", "switchType", "\"momentary\"", "00XX0200003001@0007/1");
    // tuya
    d->options = cJSON_Parse("{\"tuyaDataPoints\":{\"1\":{\"name\":\"status\",\"type\":\"bool\",\"action\":true},"
                             "\"4\":{\"name\":\"mode\",\"type\":\"enum\",\"action\":true},"
                             "\"5\":{\"name\":\"target\",\"type\":\"value\",\"divider\":2,\"action\":true},"
                             "\"7\":{\"name\":\"status_2\",\"type\":\"bool\",\"action\":true},"
                             "\"8\":{\"name\":\"ro\",\"type\":\"bool\"}},"
                             "\"mode\":{\"enum\":[\"auto\",\"manual\",\"eco\"]},\"target\":{\"max\":30}}");
    // payload: seq(2) dp type len(2) data; seq = tsn -> mask "XX" covers only ZCL tsn, seq is a separate counter
    const char *r = act(d, "tuyaDataPoints", "status", "\"on\"");
    CHECK(!strncmp(r, "01XX0000", 8) && !strcmp(r + 10, "010100010" "1@ef00/1"));
    r = act(d, "tuyaDataPoints", "mode", "\"manual\"");
    CHECK(!strcmp(r + 10, "0404000101@ef00/1"));
    r = act(d, "tuyaDataPoints", "target", "50"); // clamped to max 30, *2 = 60
    CHECK(!strcmp(r + 10, "050200040000003c@ef00/1"));
    r = act(d, "tuyaDataPoints", "status_2", "\"off\"");
    CHECK(!strcmp(r + 10, "0701000100@ef00/1"));
    ACT_EQ(d, "tuyaDataPoints", "ro", "true", "ERR0"); // no "action":true
    ACT_EQ(d, "tuyaPowerOnStatus", "powerOnStatus", "\"on\"", "00XX02028030" "01@0006/1");
    ACT_EQ(d, "tuyaIndicatorMode", "indicatorMode", "\"inverted\"", "00XX0201803002@0006/1");
    ACT_EQ(d, "tuyaSwitchType", "switchType", "\"static\"", "00XX0230d03001@e001/1");
    cJSON_Delete(d->options);
    d->options = NULL;
    // lumi (manufacturer specific write: fc 04 + code 5f11, tsn at index 3)
    ACT_EQ(d, "lumiSwitchStatusMemory", "statusMemory", "true", "045f11XX0201021001@fcc0/1");
    ACT_EQ(d, "lumiLightStatusMemory", "statusMemory", "false", "045f11XX0219ff1000@0000/1");
    ACT_EQ(d, "lumiCoverPosition", "position", "50", "00XX02550039" "00004842@000d/1");
    ACT_EQ(d, "lumiCoverStatus", "cover", "\"stop\"", "00XX025500210200@0013/1");
    CHECK(zb_action_find("status") != NULL && zb_action_find("nope") == NULL);
    freedev(d);
}

static void test_dispatch(void)
{
    static const uint16_t cl[] = { 0, 6 };
    zb_device_t *d = mkdev(2, cl, 2);
    d->power_source = 1; // mains: homed recognizeDevice gives on/off only to mains devices
    uint8_t b[32];
    int n = hex("18 01 0a 00 00 10 01", b);
    CHECK(zb_handlers_rx(d, 2, 6, b, (uint16_t)n, NULL) == 1); // generic: status_2
    CHECK(cJSON_IsString(cJSON_GetObjectItem(d->state, "status_2")) && !strcmp(cJSON_GetObjectItem(d->state, "status_2")->valuestring, "on"));
    CHECK(zb_handlers_rx(d, 2, 6, b, (uint16_t)n, NULL) == 0); // unchanged
    n = hex("01 10 02", b);
    CHECK(zb_handlers_rx(d, 1, 6, b, (uint16_t)n, NULL) == 1); // action_1 (event key always changed)
    CHECK(zb_handlers_rx(d, 1, 6, b, (uint16_t)n, NULL) == 1);
    const char *props[] = { "level", NULL }; // description lists only level: status report ignored
    n = hex("18 01 0a 00 00 10 00", b);
    CHECK(zb_handlers_rx(d, 1, 6, b, (uint16_t)n, props) == 0);
    // set with suffix -> ep 2, generic action
    tx_n = 0;
    cJSON *v = cJSON_Parse("{\"status_2\":\"off\",\"unknown\":1}");
    CHECK(zb_handlers_set(d, 0, v, NULL) == 1 && tx_n == 1 && tx_ep[0] == 2 && tx_cluster[0] == 6);
    cJSON_Delete(v);
    v = cJSON_Parse("{\"unknown\":1}");
    CHECK(zb_handlers_set(d, 0, v, NULL) < 0);
    cJSON_Delete(v);
    // single endpoint -> no suffix; multiEp option forces it
    d->n_ep = 1;
    n = hex("18 01 0a 00 00 10 01", b);
    zb_handlers_rx(d, 1, 6, b, (uint16_t)n, NULL);
    CHECK(cJSON_GetObjectItem(d->state, "status") != NULL);
    d->options = cJSON_Parse("{\"multiEp\":true}");
    zb_handlers_rx(d, 1, 6, b, (uint16_t)n, NULL);
    CHECK(cJSON_GetObjectItem(d->state, "status_1") != NULL);
    CHECK(zb_handlers_generic_props(0x402) && !strcmp(zb_handlers_generic_props(0x402)[0], "temperature"));
    CHECK(zb_handlers_generic_props(0x1234) == NULL);
    freedev(d);
}

// ---------- MQTT ----------
static char pub_topic[32][96], pub_data[32][256];
static int pub_retain[32], pub_n, sub_n, mqtt_up = 1;
static char sub_topic[8][96];
static uint32_t g_now = 1000;
static int m_pub(const char *t, const char *data, int len, int qos, int retain)
{
    (void)qos;
    if (!mqtt_up) return -1;
    if (pub_n < 32) { snprintf(pub_topic[pub_n], 96, "%s", t); snprintf(pub_data[pub_n], 256, "%.*s", len, data); pub_retain[pub_n] = retain; pub_n++; }
    return 0;
}
static int m_sub(const char *t, int q) { (void)q; if (sub_n < 8) snprintf(sub_topic[sub_n++], 96, "%s", t); return 0; }
static const char *m_base(void) { return "XZG"; }
static uint32_t m_now(void) { return g_now; }
static zb_device_t *g_mdev;
static zb_device_t *m_find(uint64_t ieee) { return g_mdev && g_mdev->ieee == ieee ? g_mdev : NULL; }
static char set_json[128], cmd_name[32], cmd_json[128];
static uint64_t set_ieee;
static int m_set(uint64_t ieee, uint8_t ep, const char *js) { (void)ep; set_ieee = ieee; snprintf(set_json, sizeof(set_json), "%s", js); return 0; }
static int m_cmd(const char *name, const char *js) { snprintf(cmd_name, 32, "%s", name); snprintf(cmd_json, 128, "%s", js); return 0; }
static cJSON *m_status(void) { return cJSON_Parse("{\"state\":\"up\",\"adapter\":\"zstack\",\"channel\":11,\"panId\":\"1a62\",\"permitJoin\":0,\"devices\":1}"); }

static void test_mqtt(void)
{
    static const zb_mqtt_io_t io = { m_pub, m_sub, m_base, m_now };
    static const zb_mqtt_core_t core = { m_find, m_set, m_cmd, m_status };
    zb_mqtt_set_io(&io);
    zb_mqtt_set_core(&core);
    static const uint16_t cl[] = { 6 };
    g_mdev = mkdev(1, cl, 1);
    char id[17];
    zb_mqtt_ieee_str(g_mdev->ieee, id);
    CHECK(!strcmp(id, "00124b0012345678"));
    uint64_t x;
    CHECK(zb_mqtt_parse_ieee("00124B0012345678", 16, &x) && x == g_mdev->ieee);
    CHECK(!zb_mqtt_parse_ieee("00124b001234567g", 16, &x));

    pub_n = sub_n = 0;
    zb_mqtt_on_connect();
    CHECK(sub_n == 3 && !strcmp(sub_topic[0], "XZG/zigbee/+/set") && !strcmp(sub_topic[1], "XZG/zigbee/+/set/+") && !strcmp(sub_topic[2], "XZG/zigbee/cmd/+"));
    CHECK(pub_n == 1 && !strcmp(pub_topic[0], "XZG/zigbee/status") && pub_retain[0] == 1 && strstr(pub_data[0], "\"state\":\"up\""));

    // state publish + dedup + rate limit
    pub_n = 0;
    g_mdev->state = cJSON_Parse("{\"status\":\"on\",\"power\":12.3}");
    zb_mqtt_publish_device(g_mdev, false);
    CHECK(pub_n == 1 && !strcmp(pub_topic[0], "XZG/zigbee/00124b0012345678/state") && pub_retain[0] == 1);
    CHECK(!strcmp(pub_data[0], "{\"status\":\"on\",\"power\":12.3,\"linkQuality\":120}"));
    g_now += 1000;
    zb_mqtt_publish_device(g_mdev, false); // identical
    CHECK(pub_n == 1);
    zb_mqtt_publish_device(g_mdev, true); // forced
    CHECK(pub_n == 2);
    cJSON_ReplaceItemInObject(g_mdev->state, "power", cJSON_CreateNumber(13));
    g_now += 50; // < ZB_MQTT_MIN_MS -> postponed
    zb_mqtt_publish_device(g_mdev, false);
    CHECK(pub_n == 2);
    zb_mqtt_tick();
    CHECK(pub_n == 2);
    g_now += 200;
    zb_mqtt_tick();
    CHECK(pub_n == 3 && strstr(pub_data[2], "\"power\":13"));
    zb_mqtt_tick();
    CHECK(pub_n == 3);
    // events: published once, removed, identical click published again
    cJSON_AddStringToObject(g_mdev->state, "action", "singleClick");
    zb_mqtt_publish_device(g_mdev, false);
    CHECK(pub_n == 4 && strstr(pub_data[3], "singleClick") && !cJSON_GetObjectItem(g_mdev->state, "action"));
    cJSON_AddStringToObject(g_mdev->state, "action", "singleClick");
    zb_mqtt_publish_device(g_mdev, false);
    CHECK(pub_n == 5);
    zb_mqtt_publish_device(g_mdev, false); // no event, unchanged -> dedup
    CHECK(pub_n == 5);
    // retain option false
    g_now += 1000;
    g_mdev->options = cJSON_Parse("{\"retain\":false}");
    cJSON_ReplaceItemInObject(g_mdev->state, "power", cJSON_CreateNumber(14));
    zb_mqtt_publish_device(g_mdev, false);
    CHECK(pub_n == 6 && pub_retain[5] == 0);
    // global rate limit: 20/s
    g_now += 5000;
    int before = pub_n;
    for (int i = 0; i < 25; i++) zb_mqtt_publish_device(g_mdev, true), g_now += ZB_MQTT_MIN_MS;
    CHECK(pub_n - before >= 20 && pub_n <= 32);
    zb_mqtt_stats_t st;
    zb_mqtt_stats(&st);
    CHECK(st.deduped >= 2 && st.postponed >= 1);
    // broker down: pending, re-sent on tick when up
    g_now += 2000;
    mqtt_up = 0;
    cJSON_ReplaceItemInObject(g_mdev->state, "power", cJSON_CreateNumber(15));
    zb_mqtt_publish_device(g_mdev, false);
    mqtt_up = 1;
    pub_n = 0;
    g_now += 300;
    zb_mqtt_tick();
    CHECK(pub_n == 1 && strstr(pub_data[0], "\"power\":15"));
    zb_mqtt_publish_state(g_mdev->ieee); // via core find -> dedup
    CHECK(pub_n == 1);

    // avail / event / remove
    pub_n = 0;
    zb_mqtt_publish_avail(g_mdev->ieee, false);
    CHECK(!strcmp(pub_topic[0], "XZG/zigbee/00124b0012345678/avail") && !strcmp(pub_data[0], "offline") && pub_retain[0]);
    zb_mqtt_publish_event("joined", g_mdev->ieee, NULL);
    CHECK(!strcmp(pub_topic[1], "XZG/zigbee/event") && !strcmp(pub_data[1], "{\"event\":\"joined\",\"ieee\":\"00124b0012345678\"}") && !pub_retain[1]);
    zb_mqtt_remove(g_mdev->ieee);
    CHECK(pub_n == 4 && !strcmp(pub_data[2], "") && pub_retain[2] && !strcmp(pub_topic[3], "XZG/zigbee/00124b0012345678/avail") && disc_removed == g_mdev->ieee);

    // incoming
#define RX(t, dta) zb_mqtt_on_data(t, (int)strlen(t), dta, (int)strlen(dta))
    set_json[0] = 0;
    CHECK(RX("XZG/zigbee/00124b0012345678/set", "{\"status\":\"on\"}") && set_ieee == g_mdev->ieee && !strcmp(set_json, "{\"status\":\"on\"}"));
    CHECK(RX("XZG/zigbee/00124b0012345678/set/level", "128") && !strcmp(set_json, "{\"level\":128}"));
    CHECK(RX("XZG/zigbee/00124b0012345678/set/status_2", "toggle") && !strcmp(set_json, "{\"status_2\":\"toggle\"}"));
    CHECK(RX("XZG/zigbee/00124b0012345678/set/color", "[1,2,3]") && !strcmp(set_json, "{\"color\":[1,2,3]}"));
    set_json[0] = 0;
    CHECK(RX("XZG/zigbee/00124b0012345678/set", "notjson") && set_json[0] == 0);
    CHECK(RX("XZG/zigbee/00124b0012345678/set", "{}") && set_json[0] == 0);
    CHECK(!RX("XZG/zigbee/00124b0012345678/state", "{}"));
    CHECK(!RX("XZG/zigbee/zz124b0012345678/set", "{}"));
    CHECK(!RX("XZG/cmd/restart", ""));
    CHECK(!RX("other/zigbee/00124b0012345678/set", "{}"));
    CHECK(RX("XZG/zigbee/cmd/permitJoin", "{\"time\":180}") && !strcmp(cmd_name, "permitJoin") && !strcmp(cmd_json, "{\"time\":180}"));
    cmd_name[0] = 0;
    CHECK(RX("XZG/zigbee/cmd/remove", "garbage") && cmd_name[0] == 0);
    CHECK(RX("XZG/zigbee/cmd/reinterview", "") && !strcmp(cmd_name, "reinterview") && !strcmp(cmd_json, "{}"));
    zb_mqtt_stats(&st);
    CHECK(st.rx_set == 4 && st.rx_cmd == 2 && st.rx_bad >= 3);
    freedev(g_mdev);
}

// Generic mode = homed recognizeDevice: every cluster of the shared table, one read-attributes response each.
// Leleka AQ1 (7c2c67fffe5890b4, no description) values are the real ones from the S3 .80 diag (ep 5 0402 = 4590,
// ep 6 0405 = 2443, ep 7 0403 = 1009, ep 4 0400 = 0, ep 3 000c/0055 = 0.0f): the device itself sends 45.9 on the
// temperature cluster and 24.43 on the humidity cluster, the mapping is by cluster as in homed.
typedef struct { uint16_t c; const char *frame, *key; double v; } gen_case_t;
static void test_generic_table(void)
{
    static const gen_case_t cs[] = {
        { 0x0402, "18 01 01 0000 00 29 ee11", "temperature", 45.9 },      // Leleka ep 5
        { 0x0405, "18 01 01 0000 00 21 8b09", "humidity", 24.43 },        // Leleka ep 6
        { 0x0403, "18 01 01 0000 00 29 f103", "pressure", 100.9 },        // Leleka ep 7 (kPa as homed)
        { 0x0400, "18 01 01 0000 00 21 0000", "illuminance", 0 },         // Leleka ep 4
        { 0x000C, "18 01 01 5500 00 39 00000000", "analogInput", 0 },     // Leleka ep 3
        { 0x0400, "18 01 0a 0000 21 1127", "illuminance", 10 },           // 10^((10001-1)/10000) = 10 lx
        { 0x0405, "18 01 0a 0000 21 1027", "humidity", 100 },
        { 0x0405, "18 01 0a 0000 21 b80b", "humidity", 30 },              // 3000 -> 30 (homed: <= 100 stays)
        { 0x0408, "18 01 0a 0000 21 8813", "moisture", 50 },
        { 0x040D, "18 01 0a 0000 39 6f00d839", "co2", 412 },              // 0.000412 -> ppm
        { 0x042A, "18 01 0a 0000 39 00004841", "pm25", 12.5 },
        { 0x042E, "18 01 0a 0000 39 00001643", "voc", 150 },
        { 0x0008, "18 01 0a 0000 20 19", "level", 25 },
        { 0x0102, "18 01 0a 0800 20 32", "position", 50 },
    };
    static const uint16_t cl[] = { 0 };
    zb_device_t *d = mkdev(1, cl, 1);
    d->power_source = 4; // DC = mains (Leleka AQ1)
    uint8_t b[32];
    for (size_t i = 0; i < sizeof(cs) / sizeof(cs[0]); i++)
    {
        int n = hex(cs[i].frame, b);
        cJSON_Delete(d->state); d->state = NULL;
        zb_handlers_rx(d, 1, cs[i].c, b, (uint16_t)n, NULL);
        const cJSON *v = d->state ? cJSON_GetObjectItem(d->state, cs[i].key) : NULL;
        bool ok = cJSON_IsNumber(v) && fabs(v->valuedouble - cs[i].v) < 0.01;
        if (!ok) printf("  generic %04x %s: %s\n", cs[i].c, cs[i].key, v ? cJSON_PrintUnformatted(v) : "missing");
        CHECK(ok);
    }
    int n = hex("18 01 0a 0000 18 01", b); // occupancy bitmap
    cJSON_Delete(d->state); d->state = NULL;
    zb_handlers_rx(d, 1, 0x0406, b, (uint16_t)n, NULL);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(d->state, "occupancy")));
    // power conditions (homed batteryPowered): battery only on battery devices, on/off + level only on mains ones
    n = hex("18 01 0a 2100 20 c8", b);
    cJSON_Delete(d->state); d->state = NULL;
    CHECK(zb_handlers_rx(d, 1, 0x0001, b, (uint16_t)n, NULL) == 0 && zb_generic_find(d, 0x0001) == NULL);
    d->power_source = 3;
    CHECK(zb_handlers_rx(d, 1, 0x0001, b, (uint16_t)n, NULL) == 1 && cJSON_GetObjectItem(d->state, "battery"));
    n = hex("18 01 0a 0000 10 01", b);
    CHECK(zb_handlers_rx(d, 1, 0x0006, b, (uint16_t)n, NULL) == 0 && zb_generic_find(d, 0x0006) == NULL);
    // table: every measurement cluster has its homed reporting (attr/type/min/max/change) and one expose
    const zb_generic_t *g = zb_generic_find(NULL, 0x0402);
    CHECK(g && g->bind && g->n_rep == 1 && g->rep[0].type == 0x29 && g->rep[0].min == 10 && g->rep[0].max == 3600 && g->rep[0].change == 10);
    g = zb_generic_find(NULL, 0x040D);
    CHECK(g && g->n_rep == 1 && g->rep[0].type == 0x39 && !strcmp(g->exposes[0], "co2"));
    g = zb_generic_find(NULL, 0x0B04);
    CHECK(g && g->n_rep == 3 && g->rep[2].attr == 0x050B && !strcmp(g->exposes[2], "power"));
    g = zb_generic_find(NULL, 0x0500);
    CHECK(g && !g->bind && !strcmp(g->exposes[0], "alarm"));
    freedev(d);
}

int main(void)
{
    zb_handlers_set_tx(mock_tx);
    zb_handlers_set_desc_opt(mock_desc_opt);
    test_lumi_motion_golden();
    test_generic_options();
    test_zcl();
    test_zcl_readrsp();
    test_props_common();
    test_props_tuya_lumi();
    test_actions();
    test_dispatch();
    test_generic_table();
    test_mqtt();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
