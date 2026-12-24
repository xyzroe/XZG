// Legacy XZG (Arduino Preferences) -> XZG_esp-idf JSON blobs. Mapping verified against main/config.c deserialize*FromJson
// and main/board.c board_cfg_from_json (IDF defaults are what those functions use for absent keys).
#include "legacy_import.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "nvs.h"
#endif

// IDF defaults (main/config.h)
#define D_NETWORK_MASK "255.255.255.0"
#define D_ZERO "0.0.0.0"
#define D_DNS1 "1.1.1.1"
#define D_DNS2 "8.8.8.8"
#define D_NTP1 "pool.ntp.org"
#define D_NTP2 "time.google.com"
#define D_TZ "Europe/Berlin"
#define D_NM_START "23:00"
#define D_NM_END "07:00"

struct rd {
    const struct legacy_kv_ops *ops;
    const char *ns;
    int found, total;
};

static const char *rd_str(struct rd *r, const char *key, const char *def, char *buf, size_t n)
{
    r->total++;
    if (r->ops->get_str && r->ops->get_str(r->ops->ctx, r->ns, key, buf, n) == 0) {
        r->found++;
        return buf;
    }
    return def;
}

static int rd_bool(struct rd *r, const char *key, int def)
{
    uint8_t v;
    r->total++;
    if (r->ops->get_u8 && r->ops->get_u8(r->ops->ctx, r->ns, key, &v) == 0) {
        r->found++;
        return v != 0;
    }
    return def;
}

static int32_t rd_i32(struct rd *r, const char *key, int32_t def, int *present)
{
    int32_t v;
    r->total++;
    if (r->ops->get_i32 && r->ops->get_i32(r->ops->ctx, r->ns, key, &v) == 0) {
        r->found++;
        if (present) *present = 1;
        return v;
    }
    if (present) *present = 0;
    return def;
}

// putULong values are u32; tolerate a legacy build that wrote i32
static int32_t rd_ulong(struct rd *r, const char *key, int32_t def)
{
    uint32_t u;
    r->total++;
    if (r->ops->get_u32 && r->ops->get_u32(r->ops->ctx, r->ns, key, &u) == 0) {
        r->found++;
        return (int32_t)u;
    }
    int32_t v;
    if (r->ops->get_i32 && r->ops->get_i32(r->ops->ctx, r->ns, key, &v) == 0) {
        r->found++;
        return v;
    }
    return def;
}

static void add_str(cJSON *o, struct rd *r, const char *key, const char *def)
{
    char buf[130] = "";
    cJSON_AddStringToObject(o, key, rd_str(r, key, def, buf, sizeof(buf)));
}

// IP strings: validate dotted quad, else fall back (legacy wrote IPAddress::toString())
static int valid_ip(const char *s)
{
    int parts = 0, val = 0, digits = 0;
    for (const char *p = s;; p++) {
        if (*p >= '0' && *p <= '9') {
            val = val * 10 + (*p - '0');
            if (++digits > 3 || val > 255) return 0;
        } else if (*p == '.' || *p == '\0') {
            if (!digits) return 0;
            parts++;
            val = digits = 0;
            if (*p == '\0') break;
        } else {
            return 0;
        }
    }
    return parts == 4;
}

static void add_ip(cJSON *o, struct rd *r, const char *key, const char *def)
{
    char buf[32] = "";
    const char *v = rd_str(r, key, def, buf, sizeof(buf));
    cJSON_AddStringToObject(o, key, valid_ip(v) ? v : def);
}

static void add_bool(cJSON *o, struct rd *r, const char *key, int def)
{
    cJSON_AddBoolToObject(o, key, rd_bool(r, key, def));
}

static void add_int(cJSON *o, struct rd *r, const char *key, int32_t def)
{
    cJSON_AddNumberToObject(o, key, rd_i32(r, key, def, NULL));
}

static int has_ns(const struct legacy_kv_ops *ops, const char *ns)
{
    return ops->ns_exists && ops->ns_exists(ops->ctx, ns);
}

static void acc(struct legacy_import_result *out, const struct rd *r)
{
    out->keys_found += r->found;
    out->keys_total += r->total;
}

static cJSON *map_network(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    struct rd r = {ops, LEGACY_NS_NETWORK, 0, 0};
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    add_bool(o, &r, "wifiEnbl", 0);
    add_str(o, &r, "wifiSsid", "");
    add_str(o, &r, "wifiPass", "");
    add_bool(o, &r, "wifiDhcp", 1);
    add_ip(o, &r, "wifiIp", D_ZERO);
    add_ip(o, &r, "wifiMask", D_NETWORK_MASK);
    add_ip(o, &r, "wifiGate", D_ZERO);
    add_ip(o, &r, "wifiDns1", D_DNS1);
    add_ip(o, &r, "wifiDns2", D_DNS2);
    add_bool(o, &r, "ethEnbl", 1);
    add_bool(o, &r, "ethDhcp", 1);
    add_ip(o, &r, "ethIp", D_ZERO);
    add_ip(o, &r, "ethMask", D_NETWORK_MASK);
    add_ip(o, &r, "ethGate", D_ZERO);
    add_ip(o, &r, "ethDns1", D_DNS1);
    add_ip(o, &r, "ethDns2", D_DNS2);
    acc(out, &r);
    out->net_found += r.found;

    // ntpServ1/2 live in legacy system-config, in IDF network-config
    struct rd s = {ops, LEGACY_NS_SYSTEM, 0, 0};
    add_str(o, &s, "ntpServ1", D_NTP1);
    add_str(o, &s, "ntpServ2", D_NTP2);
    add_bool(o, &s, "disableWeb", 0);
    add_bool(o, &s, "webAuth", 0);
    add_str(o, &s, "webUser", "");
    add_str(o, &s, "webPass", "");
    add_bool(o, &s, "fwEnabled", 0);
    add_ip(o, &s, "fwIp", D_ZERO);
    add_ip(o, &s, "fwMask", D_NETWORK_MASK); // fwMask is new in 20261115
    acc(out, &s);
    out->sys_found += s.found;
    return o;
}

static cJSON *map_system(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    struct rd r = {ops, LEGACY_NS_SYSTEM, 0, 0};
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    // deviceId: not migrated (legacy "hostname" defaulted to the legacy device id; IDF derives its own)
    add_bool(o, &r, "disableLedUSB", 0);
    add_bool(o, &r, "disableLedPwr", 0);
    add_str(o, &r, "timeZone", D_TZ); // IANA name in both firmwares; IDF timesync.c converts to POSIX
    add_bool(o, &r, "nightMode", 0);
    add_str(o, &r, "startHour", D_NM_START);
    add_str(o, &r, "endHour", D_NM_END);
    // legacy WORK_MODE_NETWORK=0, WORK_MODE_USB=1 == IDF workMode
    cJSON_AddNumberToObject(o, "workMode", rd_i32(&r, "workMode", 0, NULL) ? 1 : 0);
    acc(out, &r);
    out->sys_found += r.found;
    return o;
}

static cJSON *map_mqtt(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    struct rd r = {ops, LEGACY_NS_MQTT, 0, 0};
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    add_bool(o, &r, "enable", 0);
    add_str(o, &r, "server", "");
    add_int(o, &r, "port", 1883);
    add_str(o, &r, "user", "");
    add_str(o, &r, "pass", "");
    add_str(o, &r, "topic", "XZG");
    cJSON_AddNumberToObject(o, "update", rd_i32(&r, "updateInt", 60, NULL));
    add_bool(o, &r, "discovery", 1);
    cJSON_AddBoolToObject(o, "homed", 0);
    cJSON_AddStringToObject(o, "haPrefix", "homeassistant");
    cJSON_AddStringToObject(o, "homedPrefix", "homed");
    cJSON_AddNumberToObject(o, "reconnect", rd_ulong(&r, "reconnectInt", 15)); // putULong in legacy
    acc(out, &r);
    return o;
}

static cJSON *map_vpn(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    struct rd r = {ops, LEGACY_NS_VPN, 0, 0};
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    add_bool(o, &r, "wgEnable", 0);
    add_ip(o, &r, "wgLocalIP", D_ZERO);
    add_ip(o, &r, "wgLocalSubnet", D_NETWORK_MASK);
    add_int(o, &r, "wgLocalPort", 0);
    add_ip(o, &r, "wgLocalGateway", D_ZERO);
    add_str(o, &r, "wgLocalPrivKey", "");
    add_str(o, &r, "wgEndAddr", "");
    add_str(o, &r, "wgEndPubKey", "");
    add_int(o, &r, "wgEndPort", 0);
    add_ip(o, &r, "wgAllowedIP", D_ZERO);
    add_ip(o, &r, "wgAllowedMask", D_NETWORK_MASK);
    add_bool(o, &r, "wgMakeDefault", 0);
    add_str(o, &r, "wgPreSharedKey", "");
    cJSON_AddNumberToObject(o, "wgKeepalive", 25); // not a legacy setting
    acc(out, &r);
    return o;
}

// Arduino eth_phy_type_t (core 2.0.x) index -> IDF phy name. [unverified: Arduino headers not on this machine]
static const char *phy_name_from_legacy(int v)
{
    switch (v) {
    case 0: return "LAN8720";
    case 1: return "TLK110";
    case 2: return "RTL8201";
    case 3: return "DP83848";
    case 4: return "GENERIC"; // DM9051
    case 5: // KSZ8041
    case 6: return "KSZ80XX"; // KSZ8081
    default: return "LAN8720";
    }
}

static const char *clk_name_from_legacy(int v)
{
    static const char *n[] = {"0_IN", "0_OUT", "16_OUT", "17_OUT"};
    return (v >= 0 && v < 4) ? n[v] : n[0];
}

static void put_pin(cJSON *o, struct rd *r, const char *lkey, const char *jkey)
{
    int p;
    int32_t v = rd_i32(r, lkey, -1, &p);
    if (p) cJSON_AddNumberToObject(o, jkey, v);
}

static void put_plr(cJSON *o, struct rd *r, const char *lkey, const char *jkey)
{
    int p;
    int32_t v = rd_i32(r, lkey, 1, &p);
    cJSON_AddNumberToObject(o, jkey, (p && v >= 0) ? v : 1); // legacy default -1 -> IDF default 1
}

static cJSON *map_hw(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    struct rd r = {ops, LEGACY_NS_HW, 0, 0};
    char board[64] = "";
    if (rd_str(&r, "board", "", board, sizeof(board)) != board || !board[0]) {
        acc(out, &r);
        return NULL; // no legacy board -> let IDF autodetect
    }
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    cJSON_AddStringToObject(o, "name", board);
    cJSON_AddStringToObject(o, "vendor", "");
    cJSON_AddStringToObject(o, "logo", "");
    cJSON_AddStringToObject(o, "css", "");
    // 4 = HW_USER (name known to boards.json), 3 = HW_MANUAL (UI asks the user to confirm)
    int known = ops->board_known && ops->board_known(ops->ctx, board);
    cJSON_AddNumberToObject(o, "status", known ? 4 : 3);

    struct rd s = {ops, LEGACY_NS_SYSTEM, 0, 0};
    // legacy shows raw - tempOffset, IDF shows raw + tempOffset -> invert the sign
    cJSON_AddNumberToObject(o, "tempOffset", -rd_i32(&s, "tempOffset", 0, NULL));
    int32_t speed = rd_i32(&s, "serialSpeed", 115200, NULL);
    int32_t tcp = rd_i32(&s, "socketPort", 6638, NULL);
    acc(out, &s);

    cJSON *eth = cJSON_AddObjectToObject(o, "eth");
    cJSON_AddStringToObject(eth, "phy", phy_name_from_legacy(rd_i32(&r, "phyType", 0, NULL)));
    cJSON_AddNumberToObject(eth, "addr", rd_i32(&r, "addr", 0, NULL));
    cJSON_AddNumberToObject(eth, "pwr", rd_i32(&r, "pwrPin", -1, NULL));
    cJSON_AddNumberToObject(eth, "mdc", rd_i32(&r, "mdcPin", -1, NULL));
    cJSON_AddNumberToObject(eth, "mdio", rd_i32(&r, "mdiPin", -1, NULL));
    cJSON_AddStringToObject(eth, "clk", clk_name_from_legacy(rd_i32(&r, "clkMode", 0, NULL)));

    cJSON *u = cJSON_AddObjectToObject(o, "uart1");
    put_pin(u, &r, "zbTxPin", "tx");
    put_pin(u, &r, "zbRxPin", "rx");
    put_pin(u, &r, "zbRstPin", "rst");
    put_pin(u, &r, "zbBslPin", "bsl");
    cJSON_AddNumberToObject(u, "baud", speed >= 9600 ? speed / 9600 : 12); // IDF baud = multiplier of 9600
    cJSON_AddNumberToObject(u, "tcpPort", (tcp > 0 && tcp < 65536) ? tcp : 6638);
    cJSON_AddNumberToObject(u, "role", 1); // Z-Stack (all legacy XZG radios were driven as ZNP)

    cJSON *m = cJSON_AddObjectToObject(o, "misc");
    put_pin(m, &r, "btnPin", "btn");
    put_plr(m, &r, "btnPlr", "btnPlr");
    put_pin(m, &r, "uartSelPin", "uartSel");
    put_plr(m, &r, "uartSelPlr", "uartSelPlr");
    put_pin(m, &r, "ledModePin", "ledMode");
    put_plr(m, &r, "ledModePlr", "ledModePlr");
    put_pin(m, &r, "ledPwrPin", "ledPwr");
    put_plr(m, &r, "ledPwrPlr", "ledPwrPlr");
    acc(out, &r);
    return o;
}

// configHw.json (legacy LittleFS file, 20240914 shape: flat keys identical to the old hw-config NVS keys) -> IDF hw-config.
// Serves the hw-config namespace from the parsed JSON; every other namespace (system-config: serialSpeed, socketPort,
// tempOffset) is delegated to base (may be NULL -> defaults).
struct hwjson_ctx {
    const cJSON *j;
    const struct legacy_kv_ops *base;
};

static const cJSON *hj_item(struct hwjson_ctx *c, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive((cJSON *)c->j, key);
}

static int hj_str(void *x, const char *ns, const char *k, char *o, size_t n)
{
    struct hwjson_ctx *c = x;
    if (strcmp(ns, LEGACY_NS_HW)) return c->base ? c->base->get_str(c->base->ctx, ns, k, o, n) : -1;
    const cJSON *it = hj_item(c, k);
    if (!cJSON_IsString(it) || !it->valuestring) return -1;
    strncpy(o, it->valuestring, n - 1);
    o[n - 1] = 0;
    return 0;
}

static int hj_i32(void *x, const char *ns, const char *k, int32_t *o)
{
    struct hwjson_ctx *c = x;
    if (strcmp(ns, LEGACY_NS_HW)) return c->base ? c->base->get_i32(c->base->ctx, ns, k, o) : -1;
    const cJSON *it = hj_item(c, k);
    if (!cJSON_IsNumber(it)) return -1;
    *o = (int32_t)it->valuedouble;
    return 0;
}

static int hj_u8(void *x, const char *ns, const char *k, uint8_t *o)
{
    struct hwjson_ctx *c = x;
    return (strcmp(ns, LEGACY_NS_HW) && c->base) ? c->base->get_u8(c->base->ctx, ns, k, o) : -1;
}

static int hj_u32(void *x, const char *ns, const char *k, uint32_t *o)
{
    struct hwjson_ctx *c = x;
    return (strcmp(ns, LEGACY_NS_HW) && c->base) ? c->base->get_u32(c->base->ctx, ns, k, o) : -1;
}

static int hj_ns(void *x, const char *ns)
{
    struct hwjson_ctx *c = x;
    return strcmp(ns, LEGACY_NS_HW) ? (c->base ? c->base->ns_exists(c->base->ctx, ns) : 0) : 1;
}

static int hj_known(void *x, const char *b)
{
    struct hwjson_ctx *c = x;
    return c->base && c->base->board_known && c->base->board_known(c->base->ctx, b);
}

cJSON *legacy_hw_from_json(const char *json, const struct legacy_kv_ops *base)
{
    if (!json) return NULL;
    cJSON *j = cJSON_Parse(json);
    if (!j) return NULL;
    struct hwjson_ctx c = {j, base};
    struct legacy_kv_ops ops = {&c, hj_str, hj_u8, hj_i32, hj_u32, hj_ns, hj_known};
    struct legacy_import_result dummy = {0};
    cJSON *hw = map_hw(&ops, &dummy);
    cJSON_Delete(j);
    return hw;
}

void legacy_import_free(struct legacy_import_result *r)
{
    if (!r) return;
    cJSON_Delete(r->network);
    cJSON_Delete(r->system);
    cJSON_Delete(r->mqtt);
    cJSON_Delete(r->vpn);
    cJSON_Delete(r->hw);
    memset(r, 0, sizeof(*r));
}

int legacy_import_to_json(const struct legacy_kv_ops *ops, struct legacy_import_result *out)
{
    if (!ops || !out) return -1;
    memset(out, 0, sizeof(*out));
    // A blob is kept only when at least one legacy key was really read for it: otherwise it would be pure defaults
    // and must never overwrite an existing storage/* blob.
    int f0;
    // network blob also needs system-config (ntp, web, fw), so build it when either exists
    f0 = out->keys_found;
    if (has_ns(ops, LEGACY_NS_NETWORK) || has_ns(ops, LEGACY_NS_SYSTEM)) out->network = map_network(ops, out);
    if (out->net_found + out->sys_found == 0) { cJSON_Delete(out->network); out->network = NULL; }
    f0 = out->keys_found;
    if (has_ns(ops, LEGACY_NS_SYSTEM)) out->system = map_system(ops, out);
    if (out->sys_found == 0) { cJSON_Delete(out->system); out->system = NULL; }
    f0 = out->keys_found;
    if (has_ns(ops, LEGACY_NS_MQTT)) out->mqtt = map_mqtt(ops, out);
    if (out->keys_found == f0) { cJSON_Delete(out->mqtt); out->mqtt = NULL; }
    f0 = out->keys_found;
    if (has_ns(ops, LEGACY_NS_VPN)) out->vpn = map_vpn(ops, out);
    if (out->keys_found == f0) { cJSON_Delete(out->vpn); out->vpn = NULL; }
    // hw: kept whenever a board name was found (map_hw returns NULL otherwise)
    if (has_ns(ops, LEGACY_NS_HW)) out->hw = map_hw(ops, out);
    return 0;
}

int legacy_erase_namespaces(const struct legacy_kv_ops *ops, int (*erase)(void *ctx, const char *ns), void *ctx)
{
    static const char *ns[] = {LEGACY_NS_SYSTEM, LEGACY_NS_NETWORK, LEGACY_NS_MQTT, LEGACY_NS_VPN, LEGACY_NS_HW};   // system first: see legacy_settings_present()
    int n = 0;
    for (size_t i = 0; i < sizeof(ns) / sizeof(*ns); i++) {
        if (!has_ns(ops, ns[i])) continue;   // never touch (or create) absent namespaces
        if (erase(ctx, ns[i]) != 0) return -1;
        n++;
    }
    return n;
}

cJSON *legacy_access(cJSON *network, const char *salt, void (*sha256)(const uint8_t *d, size_t n, uint8_t out[32]))
{
    cJSON *en = cJSON_GetObjectItem(network, "webAuth"), *u = cJSON_GetObjectItem(network, "webUser"), *p = cJSON_GetObjectItem(network, "webPass");
    cJSON *o = NULL;
    if (cJSON_IsTrue(en) && cJSON_IsString(u) && cJSON_IsString(p) && u->valuestring[0] && strlen(u->valuestring) <= 32 && p->valuestring[0]) {
        char b[100], h[16 + 1 + 64 + 1];
        uint8_t d[32];
        snprintf(b, sizeof b, "%s%s", salt, p->valuestring);
        sha256((const uint8_t *)b, strlen(b), d);
        int n = snprintf(h, sizeof h, "%.16s$", salt);
        for (int i = 0; i < 32; i++) n += snprintf(h + n, sizeof h - n, "%02x", d[i]);
        o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "authEn", 1);
        cJSON_AddStringToObject(o, "user", u->valuestring);
        cJSON_AddStringToObject(o, "pass", h);
    }
    if (cJSON_IsString(p)) cJSON_SetValuestring(p, "");
    return o;
}

static const char *secret_keys[] = {"wifiPass", "apPass", "webPass", "pass", "wgLocalPrivKey", "wgPreSharedKey", "hnJoinCode"};

char *legacy_import_print_masked(const cJSON *blob)
{
    if (!blob) return NULL;
    cJSON *c = cJSON_Duplicate(blob, 1);
    if (!c) return NULL;
    for (size_t i = 0; i < sizeof(secret_keys) / sizeof(*secret_keys); i++) {
        cJSON *it = cJSON_GetObjectItem(c, secret_keys[i]);
        if (cJSON_IsString(it) && it->valuestring[0]) cJSON_SetValuestring(it, "***");
    }
    char *s = cJSON_PrintUnformatted(c);
    cJSON_Delete(c);
    return s;
}

#ifdef ESP_PLATFORM
static int nv_open(const char *ns, nvs_handle_t *h)
{
    return nvs_open(ns, NVS_READONLY, h) == ESP_OK ? 0 : -1;
}

static int nv_str(void *c, const char *ns, const char *k, char *out, size_t n)
{
    (void)c;
    nvs_handle_t h;
    if (nv_open(ns, &h)) return -1;
    size_t len = n;
    esp_err_t e = nvs_get_str(h, k, out, &len);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

static int nv_u8(void *c, const char *ns, const char *k, uint8_t *out)
{
    (void)c;
    nvs_handle_t h;
    if (nv_open(ns, &h)) return -1;
    esp_err_t e = nvs_get_u8(h, k, out);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

static int nv_i32(void *c, const char *ns, const char *k, int32_t *out)
{
    (void)c;
    nvs_handle_t h;
    if (nv_open(ns, &h)) return -1;
    esp_err_t e = nvs_get_i32(h, k, out);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

static int nv_u32(void *c, const char *ns, const char *k, uint32_t *out)
{
    (void)c;
    nvs_handle_t h;
    if (nv_open(ns, &h)) return -1;
    esp_err_t e = nvs_get_u32(h, k, out);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

static int nv_ns(void *c, const char *ns)
{
    (void)c;
    nvs_handle_t h;
    if (nv_open(ns, &h)) return 0;
    nvs_close(h);
    return 1;
}

static const struct legacy_kv_ops nvs_ops = {NULL, nv_str, nv_u8, nv_i32, nv_u32, nv_ns, NULL};

const struct legacy_kv_ops *legacy_nvs_ops(void)
{
    return &nvs_ops;
}

static int nv_erase_ns(void *c, const char *ns)
{
    (void)c;
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READWRITE, &h) != ESP_OK) return -1;
    esp_err_t e = nvs_erase_all(h);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

int legacy_settings_present(void)
{
    // every legacy firmware keeps keys in system-config; the namespace name itself survives an erase, so look for a key
    nvs_iterator_t it = NULL;
    int found = nvs_entry_find("nvs", LEGACY_NS_SYSTEM, NVS_TYPE_ANY, &it) == ESP_OK && it;
    nvs_release_iterator(it);
    return found;
}

int legacy_erase_legacy_namespaces(void)
{
    return legacy_erase_namespaces(&nvs_ops, nv_erase_ns, NULL) < 0 ? -1 : 0;   // probes with NVS_READONLY (nv_ns), idempotent
}
#endif
