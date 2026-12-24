// Host unit test for legacy_import (no ESP headers). Run: ./run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "legacy_import.h"

struct ent { const char *ns, *key; char type; const char *s; long n; };
struct fake { const struct ent *e; int cnt; };

static const struct ent *find(struct fake *f, const char *ns, const char *k, char type)
{
    for (int i = 0; i < f->cnt; i++)
        if (!strcmp(f->e[i].ns, ns) && !strcmp(f->e[i].key, k) && f->e[i].type == type) return &f->e[i];
    return NULL;
}
static int g_str(void *c, const char *ns, const char *k, char *o, size_t n)
{ const struct ent *e = find(c, ns, k, 's'); if (!e) return -1; strncpy(o, e->s, n - 1); o[n - 1] = 0; return 0; }
static int g_u8(void *c, const char *ns, const char *k, uint8_t *o)
{ const struct ent *e = find(c, ns, k, 'b'); if (!e) return -1; *o = (uint8_t)e->n; return 0; }
static int g_i32(void *c, const char *ns, const char *k, int32_t *o)
{ const struct ent *e = find(c, ns, k, 'i'); if (!e) return -1; *o = (int32_t)e->n; return 0; }
static int g_u32(void *c, const char *ns, const char *k, uint32_t *o)
{ const struct ent *e = find(c, ns, k, 'u'); if (!e) return -1; *o = (uint32_t)e->n; return 0; }
static int g_ns(void *c, const char *ns)
{ struct fake *f = c; for (int i = 0; i < f->cnt; i++) if (!strcmp(f->e[i].ns, ns)) return 1; return 0; }
static int g_known(void *c, const char *b) { (void)c; return !strcmp(b, "XZG-ZB-GW"); }

#define S(ns, k, v) {ns, k, 's', v, 0}
#define B(ns, k, v) {ns, k, 'b', NULL, v}
#define I(ns, k, v) {ns, k, 'i', NULL, v}
#define U(ns, k, v) {ns, k, 'u', NULL, v}

static const struct ent t2024[] = {
    B("network-config", "wifiEnbl", 1), S("network-config", "wifiSsid", "HomeNet"), S("network-config", "wifiPass", "wifi-secret"),
    B("network-config", "wifiDhcp", 0), S("network-config", "wifiIp", "192.168.1.50"), S("network-config", "wifiMask", "255.255.255.0"),
    S("network-config", "wifiGate", "192.168.1.1"), S("network-config", "wifiDns1", "192.168.1.1"),
    B("network-config", "ethEnbl", 1), B("network-config", "ethDhcp", 1), I("network-config", "wifiPwr", 80),
    S("system-config", "ntpServ1", "ntp.local"), S("system-config", "timeZone", "Europe/Kyiv"), B("system-config", "webAuth", 1),
    S("system-config", "webUser", "admin"), S("system-config", "webPass", "web-secret"), I("system-config", "workMode", 1),
    S("system-config", "hostname", "XZG"),
    B("mqtt-config", "enable", 1), S("mqtt-config", "server", "mqtt.local"), I("mqtt-config", "port", 8883),
    S("mqtt-config", "user", "u"), S("mqtt-config", "pass", "mqtt-secret"), S("mqtt-config", "topic", "my/xzg"),
    I("mqtt-config", "updateInt", 30), U("mqtt-config", "reconnectInt", 20),
    B("vpn-config", "wgEnable", 1), S("vpn-config", "wgLocalIP", "10.0.0.2"), I("vpn-config", "wgLocalPort", 33333),
    S("vpn-config", "wgLocalPrivKey", "PRIVKEY="), S("vpn-config", "wgEndAddr", "vpn.example.org"),
    S("vpn-config", "wgEndPubKey", "PUBKEY="), I("vpn-config", "wgEndPort", 51820), S("vpn-config", "wgAllowedIP", "0.0.0.0"),
    S("vpn-config", "wgAllowedMask", "0.0.0.0"), B("vpn-config", "wgMakeDefault", 1), S("vpn-config", "wgPreSharedKey", "PSK="),
    B("vpn-config", "hnEnable", 1),
};

static const struct ent t2026[] = {
    S("network-config", "wifiSsid", "OnlyOne"),
    B("system-config", "disableWeb", 0), S("system-config", "fwMask", "255.255.0.0"), B("system-config", "fwEnabled", 1),
    S("system-config", "fwIp", "10.1.1.1"), I("system-config", "serialSpeed", 230400), I("system-config", "socketPort", 6639),
    I("system-config", "tempOffset", -3),
    S("hw-config", "board", "XZG-ZB-GW"), I("hw-config", "addr", 1), I("hw-config", "pwrPin", 12), I("hw-config", "mdcPin", 23),
    I("hw-config", "mdiPin", 18), I("hw-config", "phyType", 0), I("hw-config", "clkMode", 3),
    I("hw-config", "zbTxPin", 4), I("hw-config", "zbRxPin", 36), I("hw-config", "zbRstPin", 5),
    I("hw-config", "btnPin", 35), I("hw-config", "btnPlr", 0), I("hw-config", "ledPwrPin", 2), I("hw-config", "ledPwrPlr", -1),
};

static const struct ent tunk[] = { S("hw-config", "board", "Weird Board"), I("hw-config", "phyType", 6) };

static const char *js(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsString(i)); return i->valuestring; }
static double jn(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsNumber(i)); return i->valuedouble; }
static int jb(const cJSON *o, const char *k) { const cJSON *i = cJSON_GetObjectItem(o, k); assert(cJSON_IsBool(i)); return cJSON_IsTrue(i); }
#define EQS(o, k, v) do { if (strcmp(js(o, k), v)) { printf("FAIL %s: '%s' != '%s'\n", k, js(o, k), v); return 1; } } while (0)
#define EQN(o, k, v) do { if (jn(o, k) != (v)) { printf("FAIL %s: %g != %g\n", k, jn(o, k), (double)(v)); return 1; } } while (0)
#define EQB(o, k, v) do { if (jb(o, k) != (v)) { printf("FAIL %s\n", k); return 1; } } while (0)

static struct legacy_kv_ops mk(struct fake *f)
{
    struct legacy_kv_ops o = {f, g_str, g_u8, g_i32, g_u32, g_ns, g_known};
    return o;
}

struct erlog { const char *ns[8]; int n; int fail_at; };
static int do_erase(void *c, const char *ns)
{ struct erlog *l = c; if (l->n == l->fail_at) return -1; l->ns[l->n++] = ns; return 0; }

static char sha_in[100];
static void fake_sha(const uint8_t *d, size_t n, uint8_t out[32])
{
    assert(n < sizeof sha_in);
    memcpy(sha_in, d, n); sha_in[n] = 0;
    memset(out, 0, 32); out[0] = (uint8_t)n; out[30] = 0xff; out[31] = 2;
}

int main(void)
{
    // ---- 20240914-style: four namespaces, no hw-config
    struct fake f1 = {t2024, sizeof(t2024) / sizeof(*t2024)};
    struct legacy_kv_ops o1 = mk(&f1);
    struct legacy_import_result r;
    assert(legacy_import_to_json(&o1, &r) == 0);
    assert(r.network && r.system && r.mqtt && r.vpn && !r.hw);
    EQB(r.network, "wifiEnbl", 1); EQS(r.network, "wifiSsid", "HomeNet"); EQS(r.network, "wifiPass", "wifi-secret");
    EQB(r.network, "wifiDhcp", 0); EQS(r.network, "wifiIp", "192.168.1.50"); EQS(r.network, "wifiGate", "192.168.1.1");
    EQS(r.network, "wifiDns1", "192.168.1.1"); EQS(r.network, "wifiDns2", "8.8.8.8"); // missing -> IDF default
    EQB(r.network, "ethEnbl", 1); EQB(r.network, "ethDhcp", 1); EQS(r.network, "ethMask", "255.255.255.0");
    EQS(r.network, "ntpServ1", "ntp.local"); EQS(r.network, "ntpServ2", "time.google.com");
    EQB(r.network, "webAuth", 1); EQS(r.network, "webUser", "admin"); EQS(r.network, "webPass", "web-secret");
    EQS(r.network, "fwMask", "255.255.255.0"); // no fwMask in 20240914
    // web login -> accessCfg as main/access.c reads it; the clear-text password goes away
    cJSON *acc = legacy_access(r.network, "00112233aabbccdd", fake_sha);
    assert(acc); EQB(acc, "authEn", 1); EQS(acc, "user", "admin");
    EQS(acc, "pass", "00112233aabbccdd$" "1a" "0000000000000000000000000000000000000000000000000000000000" "ff" "02");
    assert(!strcmp(sha_in, "00112233aabbccddweb-secret"));
    char *mm = legacy_import_print_masked(acc); assert(!strstr(mm, "00112233")); free(mm); cJSON_Delete(acc);
    EQS(r.network, "webPass", "");
    assert(!legacy_access(r.network, "00112233aabbccdd", fake_sha));   // no password: no login that nobody could pass
    cJSON_SetValuestring(cJSON_GetObjectItem(r.network, "webPass"), "x");
    cJSON_ReplaceItemInObject(r.network, "webAuth", cJSON_CreateFalse());
    assert(!legacy_access(r.network, "00112233aabbccdd", fake_sha)); EQS(r.network, "webPass", "");
    assert(!cJSON_GetObjectItem(r.network, "wifiPwr"));
    EQS(r.system, "timeZone", "Europe/Kyiv"); EQN(r.system, "workMode", 1); EQS(r.system, "startHour", "23:00");
    assert(!cJSON_GetObjectItem(r.system, "hostname"));
    EQB(r.mqtt, "enable", 1); EQS(r.mqtt, "server", "mqtt.local"); EQN(r.mqtt, "port", 8883); EQS(r.mqtt, "topic", "my/xzg");
    EQS(r.mqtt, "pass", "mqtt-secret"); EQN(r.mqtt, "update", 30); EQN(r.mqtt, "reconnect", 20);
    EQB(r.mqtt, "discovery", 1); EQS(r.mqtt, "haPrefix", "homeassistant");
    EQB(r.vpn, "wgEnable", 1); EQS(r.vpn, "wgLocalIP", "10.0.0.2"); EQS(r.vpn, "wgLocalPrivKey", "PRIVKEY=");
    EQS(r.vpn, "wgEndPubKey", "PUBKEY="); EQN(r.vpn, "wgEndPort", 51820); EQS(r.vpn, "wgPreSharedKey", "PSK=");
    EQB(r.vpn, "wgMakeDefault", 1); EQN(r.vpn, "wgKeepalive", 25);
    assert(!cJSON_GetObjectItem(r.vpn, "hnEnable"));
    // masking: no secret may survive in the printable form
    char *m = legacy_import_print_masked(r.network);
    assert(!strstr(m, "wifi-secret") && !strstr(m, "web-secret") && strstr(m, "***") && strstr(m, "HomeNet"));
    free(m);
    m = legacy_import_print_masked(r.vpn);
    assert(!strstr(m, "PRIVKEY") && !strstr(m, "PSK=") && strstr(m, "PUBKEY="));
    free(m);
    m = legacy_import_print_masked(r.mqtt);
    assert(!strstr(m, "mqtt-secret"));
    free(m);
    assert(r.keys_found > 30 && r.keys_total > r.keys_found);
    legacy_import_free(&r);

    // ---- 20261115-style: sparse network-config, hw-config present, missing keys -> IDF defaults
    struct fake f2 = {t2026, sizeof(t2026) / sizeof(*t2026)};
    struct legacy_kv_ops o2 = mk(&f2);
    assert(legacy_import_to_json(&o2, &r) == 0);
    assert(r.network && r.system && !r.mqtt && !r.vpn && r.hw);
    EQS(r.network, "wifiSsid", "OnlyOne"); EQB(r.network, "wifiEnbl", 0); EQB(r.network, "wifiDhcp", 1);
    EQB(r.network, "ethEnbl", 1); EQS(r.network, "wifiMask", "255.255.255.0"); EQS(r.network, "ethDns1", "1.1.1.1");
    EQB(r.network, "fwEnabled", 1); EQS(r.network, "fwIp", "10.1.1.1"); EQS(r.network, "fwMask", "255.255.0.0");
    EQS(r.system, "timeZone", "Europe/Berlin"); EQN(r.system, "workMode", 0); EQB(r.system, "nightMode", 0);
    EQS(r.hw, "name", "XZG-ZB-GW"); EQN(r.hw, "status", 4); EQN(r.hw, "tempOffset", 3);
    const cJSON *eth = cJSON_GetObjectItem(r.hw, "eth");
    EQS(eth, "phy", "LAN8720"); EQN(eth, "addr", 1); EQN(eth, "pwr", 12); EQN(eth, "mdc", 23); EQN(eth, "mdio", 18); EQS(eth, "clk", "17_OUT");
    const cJSON *u = cJSON_GetObjectItem(r.hw, "uart1");
    EQN(u, "tx", 4); EQN(u, "rx", 36); EQN(u, "rst", 5); assert(!cJSON_GetObjectItem(u, "bsl")); // absent -> board.c default -1
    EQN(u, "baud", 24); EQN(u, "tcpPort", 6639); EQN(u, "role", 1);
    const cJSON *mi = cJSON_GetObjectItem(r.hw, "misc");
    EQN(mi, "btn", 35); EQN(mi, "btnPlr", 0); EQN(mi, "ledPwr", 2); EQN(mi, "ledPwrPlr", 1); // -1 polarity -> IDF default 1
    assert(!cJSON_GetObjectItem(mi, "uartSel"));
    legacy_import_free(&r);

    // ---- unknown board -> HW_MANUAL (3), phyType 6 (KSZ8081) -> KSZ80XX; defaults elsewhere
    struct fake f3 = {tunk, 2};
    struct legacy_kv_ops o3 = mk(&f3);
    assert(legacy_import_to_json(&o3, &r) == 0);
    assert(!r.network && !r.system && r.hw);
    EQN(r.hw, "status", 3); EQS(cJSON_GetObjectItem(r.hw, "eth"), "phy", "KSZ80XX");
    EQN(cJSON_GetObjectItem(r.hw, "uart1"), "baud", 12);
    legacy_import_free(&r);

    // ---- empty NVS -> nothing produced
    struct fake f4 = {NULL, 0};
    struct legacy_kv_ops o4 = mk(&f4);
    assert(legacy_import_to_json(&o4, &r) == 0);
    assert(!r.network && !r.system && !r.mqtt && !r.vpn && !r.hw);
    legacy_import_free(&r);

    // ---- erase: only existing namespaces, never `storage`, idempotent
    struct erlog lg = {{0}, 0, -1};
    assert(legacy_erase_namespaces(&o1, do_erase, &lg) == 4);   // t2024: no hw-config
    for (int i = 0; i < lg.n; i++) assert(strcmp(lg.ns[i], "storage") && strcmp(lg.ns[i], "hw-config"));
    struct erlog lg4 = {{0}, 0, -1};
    assert(legacy_erase_namespaces(&o4, do_erase, &lg4) == 0 && lg4.n == 0);   // nothing exists -> nothing erased/created
    struct erlog lgf = {{0}, 0, 1};
    assert(legacy_erase_namespaces(&o1, do_erase, &lgf) == -1);

    // ---- marker guard

    // ---- namespace present but no readable key -> no blob (must not overwrite storage/* with defaults)
    static const struct ent tjunk[] = { B("mqtt-config", "unknownKey", 1), B("vpn-config", "other", 1) };
    struct fake fj = {tjunk, 2};
    struct legacy_kv_ops oj = mk(&fj);
    assert(legacy_import_to_json(&oj, &r) == 0);
    assert(!r.network && !r.system && !r.mqtt && !r.vpn && !r.hw);
    legacy_import_free(&r);

    printf("OK: all legacy_import host tests passed\n");
    return 0;
}
