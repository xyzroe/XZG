// Real-device fixture test: sanitized NVS dump + configHw.json of an Olizig board (legacy 20240914) through legacy_import.
// Fixtures are in ./fixtures (run from this dir, see run.sh). Secrets in the fixtures are already "***".
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "legacy_import.h"

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc(n + 1);
    assert(fread(b, 1, n, f) == (size_t)n);
    b[n] = 0;
    fclose(f);
    return b;
}

static cJSON *g_fx; // {"ns/key": {ns,type,value}}

static const cJSON *look(const char *ns, const char *k, const char *type)
{
    char key[96];
    snprintf(key, sizeof key, "%s/%s", ns, k);
    const cJSON *e = cJSON_GetObjectItem(g_fx, key);
    if (!e) return NULL;
    const cJSON *t = cJSON_GetObjectItem(e, "type");
    if (strcmp(t->valuestring, type)) return NULL;
    return cJSON_GetObjectItem(e, "value");
}
static int f_str(void *c, const char *ns, const char *k, char *o, size_t n)
{ (void)c; const cJSON *v = look(ns, k, "str"); if (!v) return -1; strncpy(o, v->valuestring, n - 1); o[n - 1] = 0; return 0; }
static int f_u8(void *c, const char *ns, const char *k, uint8_t *o)
{ (void)c; const cJSON *v = look(ns, k, "u8"); if (!v) return -1; *o = (uint8_t)v->valuedouble; return 0; }
static int f_i32(void *c, const char *ns, const char *k, int32_t *o)
{ (void)c; const cJSON *v = look(ns, k, "i32"); if (!v) return -1; *o = (int32_t)v->valuedouble; return 0; }
static int f_u32(void *c, const char *ns, const char *k, uint32_t *o)
{ (void)c; const cJSON *v = look(ns, k, "u32"); if (!v) return -1; *o = (uint32_t)v->valuedouble; return 0; }
static int f_ns(void *c, const char *ns)
{
    (void)c;
    cJSON *e;
    cJSON_ArrayForEach(e, g_fx) {
        if (!strcmp(cJSON_GetObjectItem(e, "ns")->valuestring, ns)) return 1;
    }
    return 0;
}
static int f_known(void *c, const char *b) { (void)c; return !strcmp(b, "Olizig"); }

static const char *js(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsString(i)); return i->valuestring; }
static double jn(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsNumber(i)); return i->valuedouble; }
static int jb(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsBool(i)); return cJSON_IsTrue(i); }

static void show(const char *name, const cJSON *b)
{
    char *s = b ? legacy_import_print_masked(b) : NULL;
    printf("  %s: %s\n", name, s ? s : "(absent -> IDF defaults)");
    free(s);
}

int main(void)
{
    char *txt = slurp("fixtures/olizig87_nvs.json");
    g_fx = cJSON_Parse(txt);
    assert(g_fx);
    struct legacy_kv_ops ops = {NULL, f_str, f_u8, f_i32, f_u32, f_ns, f_known};
    struct legacy_import_result r;
    assert(legacy_import_to_json(&ops, &r) == 0);
    printf("Olizig .87 NVS fixture: keys %d of %d\n", r.keys_found, r.keys_total);
    show("network", r.network); show("system", r.system); show("mqtt", r.mqtt); show("vpn", r.vpn); show("hw", r.hw);

    // the real device has system-config + vpn-config only (network-config/mqtt-config never saved; no hw-config).
    // The IDF network blob also carries ntp/web-auth keys that live in legacy system-config, so it exists with defaults.
    assert(!r.mqtt && !r.hw);
    assert(r.network && r.system && r.vpn);
    assert(jb(r.network, "wifiEnbl") == 0 && jb(r.network, "ethDhcp") == 1 && !strcmp(js(r.network, "wifiSsid"), ""));
    assert(!strcmp(js(r.network, "ntpServ1"), "pool.ntp.org") && jb(r.network, "webAuth") == 0);
    assert(!strcmp(js(r.system, "timeZone"), "Europe/Berlin"));
    assert(jn(r.system, "workMode") == 0);
    assert(!strcmp(js(r.system, "startHour"), "23:00") && !strcmp(js(r.system, "endHour"), "07:00"));
    assert(!strcmp(js(r.vpn, "wgLocalIP"), "10.8.0.2"));
    assert(jn(r.vpn, "wgEndPort") == 51820 && jn(r.vpn, "wgLocalPort") == 33333);
    assert(jb(r.vpn, "wgEnable") == 0 && jb(r.vpn, "wgMakeDefault") == 1);
    assert(!strcmp(js(r.vpn, "wgLocalPrivKey"), "***"));
    legacy_import_free(&r);

    // configHw.json (no hw-config in NVS) + system-config from the same NVS (tempOffset 16, serial 115200, port 6638)
    char *hwtxt = slurp("fixtures/olizig87_configHw.json");
    cJSON *hw = legacy_hw_from_json(hwtxt, &ops);
    assert(hw);
    printf("configHw.json -> hw-config:\n");
    show("hw", hw);
    assert(!strcmp(js(hw, "name"), "Olizig"));
    assert(jn(hw, "status") == 4); // known to boards.json -> HW_USER
    assert(jn(hw, "tempOffset") == -16);
    const cJSON *eth = cJSON_GetObjectItem(hw, "eth");
    assert(!strcmp(js(eth, "phy"), "LAN8720") && jn(eth, "addr") == 0 && jn(eth, "pwr") == 12);
    assert(jn(eth, "mdc") == 23 && jn(eth, "mdio") == 18 && !strcmp(js(eth, "clk"), "17_OUT"));
    const cJSON *u = cJSON_GetObjectItem(hw, "uart1");
    assert(jn(u, "tx") == 4 && jn(u, "rx") == 36 && jn(u, "rst") == 16 && jn(u, "bsl") == 32);
    assert(jn(u, "baud") == 12 && jn(u, "tcpPort") == 6638 && jn(u, "role") == 1);
    const cJSON *m = cJSON_GetObjectItem(hw, "misc");
    assert(jn(m, "btn") == -1 && jn(m, "btnPlr") == 0 && jn(m, "ledPwr") == -1);
    cJSON_Delete(hw);

    // without base ops: defaults for system values, unknown board -> status 3
    hw = legacy_hw_from_json(hwtxt, NULL);
    assert(hw && jn(hw, "status") == 3 && jn(hw, "tempOffset") == 0);
    cJSON_Delete(hw);
    // empty board name (the 0xFF-era file seen in the raw image) and garbage -> NULL
    assert(!legacy_hw_from_json("{\n  \"board\": \"\"\n}", &ops));
    assert(!legacy_hw_from_json("not json", &ops));
    assert(!legacy_hw_from_json(NULL, &ops));

    free(hwtxt);
    free(txt);
    cJSON_Delete(g_fx);
    printf("OK: fixture tests passed\n");
    return 0;
}
