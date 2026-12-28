// autos_rule.c - parse/validate/compile the rules JSON into one heap block, plus pure helpers (A1).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "autos_priv.h"

#define REQ (-0x7fffffffL - 1)

typedef struct {
    const au_limits_t *l;
    uint32_t mask;
    au_err_t *e;
    char path[40];
    au_node_t *nd;
    int nn, ncap;
    char *pool;
    int np, nmq, nv, npend;
    char vn[AU_VARS][12];
} pc_t;

static const char *const s_err[] = {"ok", "json", "version", "limit", "field", "type", "dup_id",
                                    "unknown_block", "unsupported", "persist", "nomem"};

const char *autos_err_name(int code)
{
    return (code >= 0 && code < (int)(sizeof s_err / sizeof s_err[0])) ? s_err[code] : "?";
}

static int fail(pc_t *c, int code, const char *f, const char *msg)
{
    if (!c->e->code) {
        c->e->code = code;
        snprintf(c->e->path, sizeof c->e->path, "%s%s%s", c->path, (f && *c->path) ? "." : "", f ? f : "");
        snprintf(c->e->msg, sizeof c->e->msg, "%s", msg);
    }
    return 0;
}

static cJSON *item(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

static int pstr(pc_t *c, const char *s, uint16_t *off)
{
    size_t n = strlen(s) + 1;
    if (c->np + n > c->l->pool) return fail(c, AU_E_LIMIT, NULL, "string pool full");
    memcpy(c->pool + c->np, s, n);
    *off = (uint16_t)c->np;
    c->np += (int)n;
    return 1;
}

static int reserve(pc_t *c, int n)
{
    if (c->nn + n > c->ncap) {
        int cap = c->ncap ? c->ncap * 2 : 64;
        while (cap < c->nn + n) cap *= 2;
        au_node_t *p = realloc(c->nd, (size_t)cap * sizeof *p);
        if (!p) return fail(c, AU_E_NOMEM, NULL, "no memory"), -1;
        c->nd = p;
        c->ncap = cap;
    }
    memset(&c->nd[c->nn], 0, (size_t)n * sizeof *c->nd);
    c->nn += n;
    return c->nn - n;
}

static int gint(pc_t *c, const cJSON *o, const char *k, long lo, long hi, long def, int32_t *out)
{
    cJSON *i = item(o, k);
    if (!i) {
        if (def == REQ) return fail(c, AU_E_FIELD, k, "missing");
        *out = (int32_t)def;
        return 1;
    }
    if (!cJSON_IsNumber(i)) return fail(c, AU_E_TYPE, k, "number expected");
    double v = i->valuedouble;
    if (v < lo || v > hi || v != (double)(long)v) return fail(c, AU_E_FIELD, k, "out of range");
    *out = (int32_t)v;
    return 1;
}

static int gu8(pc_t *c, const cJSON *o, const char *k, long lo, long hi, long def, uint8_t *out)
{
    int32_t v;
    if (!gint(c, o, k, lo, hi, def, &v)) return 0;
    *out = (uint8_t)v;
    return 1;
}

static int gbool(pc_t *c, const cJSON *o, const char *k, int def, uint8_t *out)
{
    cJSON *i = item(o, k);
    if (!i) { *out = (uint8_t)def; return 1; }
    if (!cJSON_IsBool(i)) return fail(c, AU_E_TYPE, k, "bool expected");
    *out = cJSON_IsTrue(i);
    return 1;
}

// lcode: error code when too long (field or limit)
static int gstr(pc_t *c, const cJSON *o, const char *k, size_t max, int req, uint16_t *off, int lcode)
{
    cJSON *i = item(o, k);
    *off = 0;
    if (!i) return req ? fail(c, AU_E_FIELD, k, "missing") : 1;
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, k, "string expected");
    size_t n = strlen(i->valuestring);
    if (n > max) return fail(c, lcode, k, "too long");
    if (!n && req) return fail(c, AU_E_FIELD, k, "empty");
    return pstr(c, i->valuestring, off);
}

static int genum(pc_t *c, const cJSON *o, const char *k, const char *const *list, int def, uint8_t *out)
{
    cJSON *i = item(o, k);
    if (!i) {
        if (def < 0) return fail(c, AU_E_FIELD, k, "missing");
        *out = (uint8_t)def;
        return 1;
    }
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, k, "string expected");
    for (int j = 0; list[j]; j++)
        if (!strcmp(i->valuestring, list[j])) { *out = (uint8_t)j; return 1; }
    return fail(c, AU_E_FIELD, k, "bad value");
}

static int hexv(char ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}

static int gdev(pc_t *c, const cJSON *o, int grp, au_node_t *n)
{
    cJSON *i = item(o, "dev");
    if (!i) return fail(c, AU_E_FIELD, "dev", "missing");
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, "dev", "string expected");
    const char *s = i->valuestring;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && strlen(s) == 18) {
        uint64_t v = 0;
        for (int j = 2; j < 18; j++) {
            int h = hexv(s[j]);
            if (h < 0) goto bad;
            v = v << 4 | (uint64_t)h;
        }
        n->dev = v;
        return 1;
    }
    if (grp && !strncmp(s, "group_", 6) && s[6]) {
        char *e;
        long g = strtol(s + 6, &e, 10);
        if (!*e && s[6] >= '0' && s[6] <= '9' && g >= 1 && g <= 65535) {
            n->dev = (uint64_t)g;
            n->flag |= NF_GRP;
            return 1;
        }
    }
bad:
    return fail(c, AU_E_FIELD, "dev", "bad device");
}

static int gmac(pc_t *c, const cJSON *o, au_node_t *n)
{
    cJSON *i = item(o, "mac");
    if (!i) return fail(c, AU_E_FIELD, "mac", "missing");
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, "mac", "string expected");
    const char *s = i->valuestring;
    uint64_t v = 0;
    if (strlen(s) != 17) goto bad;
    for (int j = 0; j < 6; j++) {
        int a = hexv(s[j * 3]), b = hexv(s[j * 3 + 1]);
        if (a < 0 || b < 0 || (j < 5 && s[j * 3 + 2] != ':')) goto bad;
        v = v << 8 | (uint64_t)(a << 4 | b);
    }
    n->dev = v;
    return 1;
bad:
    return fail(c, AU_E_FIELD, "mac", "bad mac");
}

static const char *const s_cmpk[] = {"eq", "ne", "lt", "gt", "le", "ge", "chg", "cross"};

static int gcmp(pc_t *c, const cJSON *o, au_node_t *n)
{
    for (int k = 0; k < 8; k++) {
        cJSON *i = item(o, s_cmpk[k]);
        if (!i) continue;
        if (n->cmp) return fail(c, AU_E_FIELD, s_cmpk[k], "one comparator only");
        n->cmp = (uint8_t)(k + 1);
        if (k < 2) {
            char b[36];
            if (cJSON_IsNumber(i)) {
                n->f = (float)i->valuedouble;
                n->numlit = 1;
                snprintf(b, sizeof b, "%g", i->valuedouble);
            } else if (cJSON_IsString(i)) {
                if (strlen(i->valuestring) > 29) return fail(c, AU_E_FIELD, s_cmpk[k], "too long");
                snprintf(b, sizeof b, "\"%s\"", i->valuestring);
            } else if (cJSON_IsBool(i)) {
                strcpy(b, cJSON_IsTrue(i) ? "true" : "false");
            } else
                return fail(c, AU_E_TYPE, s_cmpk[k], "literal expected");
            if (!pstr(c, b, &n->s2)) return 0;
        } else if (k == 6) {
            if (!cJSON_IsTrue(i)) return fail(c, AU_E_FIELD, "chg", "true only");
        } else {
            if (!cJSON_IsNumber(i)) return fail(c, AU_E_TYPE, s_cmpk[k], "number expected");
            n->f = (float)i->valuedouble;
        }
    }
    if (n->cmp == CM_CROSS) {
        static const char *const d[] = {"both", "up", "down", NULL};
        if (!genum(c, o, "dir", d, 0, &n->dir)) return 0;
    }
    return 1;
}

static int gtime(pc_t *c, const cJSON *o, const char *k, const char *ko, int32_t *out)
{
    cJSON *i = item(o, k);
    int32_t off;
    if (!i) return fail(c, AU_E_FIELD, k, "missing");
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, k, "string expected");
    if (!gint(c, o, ko, -720, 720, 0, &off)) return 0;
    const char *s = i->valuestring;
    if (!strcmp(s, "sunrise")) *out = 2720 + off;
    else if (!strcmp(s, "sunset")) *out = 4720 + off;
    else if (strlen(s) == 5 && s[2] == ':' && hexv(s[0]) >= 0 && hexv(s[0]) < 10 && hexv(s[1]) >= 0 && hexv(s[1]) < 10 &&
             hexv(s[3]) >= 0 && hexv(s[3]) < 6 && hexv(s[4]) >= 0 && hexv(s[4]) < 10 &&
             (s[0] - '0') * 10 + (s[1] - '0') < 24)
        *out = ((s[0] - '0') * 10 + (s[1] - '0')) * 60 + (s[3] - '0') * 10 + (s[4] - '0');
    else
        return fail(c, AU_E_FIELD, k, "HH:MM, sunrise or sunset");
    return 1;
}

static int gvname(pc_t *c, const cJSON *o, uint16_t *off)
{
    if (!gstr(c, o, "name", 11, 1, off, AU_E_FIELD)) return 0;
    const char *s = c->pool + *off;
    for (const char *p = s; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            return fail(c, AU_E_FIELD, "name", "bad variable name");
    for (int j = 0; j < c->nv; j++)
        if (!strcmp(c->vn[j], s)) return 1;
    if (c->nv >= AU_VARS) return fail(c, AU_E_LIMIT, "name", "too many variables");
    strcpy(c->vn[c->nv++], s);
    return 1;
}

static int gobj(pc_t *c, const cJSON *o, const char *k, int req, uint16_t *off)
{
    cJSON *i = item(o, k);
    *off = 0;
    if (!i) return req ? fail(c, AU_E_FIELD, k, "missing") : 1;
    if (!cJSON_IsObject(i)) return fail(c, AU_E_TYPE, k, "object expected");
    char *s = cJSON_PrintUnformatted(i);
    if (!s) return fail(c, AU_E_NOMEM, k, "no memory");
    int r = strlen(s) > c->l->payload ? fail(c, AU_E_LIMIT, k, "too long") : pstr(c, s, off);
    cJSON_free(s);
    return r;
}

static int gtag(pc_t *c, const cJSON *o, const char *k, const char *const *names, const uint8_t *blk)
{
    if (!cJSON_IsObject(o)) return fail(c, AU_E_TYPE, NULL, "object expected"), -1;
    cJSON *i = item(o, k);
    if (!i) return fail(c, AU_E_FIELD, k, "missing"), -1;
    if (!cJSON_IsString(i)) return fail(c, AU_E_TYPE, k, "string expected"), -1;
    for (int j = 0; names[j]; j++)
        if (!strcmp(i->valuestring, names[j])) {
            if (blk[j] && !(c->mask & blk[j])) return fail(c, AU_E_UNSUPPORTED, k, "not in this build"), -1;
            return j;
        }
    return fail(c, AU_E_UNKNOWN_BLOCK, k, "unknown block"), -1;
}

static const char *const s_tt[] = {"zb", "zb_action", "zb_avail", "zb_net", "ble", "ir", "radio", "mqtt",
                                   "time", "every", "boot", "net", "mqtt_conn", "heap", "rule", NULL};
static const uint8_t s_tb[] = {AU_BLK_ZB, AU_BLK_ZB, AU_BLK_ZB, AU_BLK_ZB, AU_BLK_BLE, AU_BLK_IR, AU_BLK_RADIO,
                               AU_BLK_MQTT, 0, 0, 0, 0, AU_BLK_MQTT, 0, 0};
static const char *const s_ct[] = {"zb", "zb_online", "ble", "time", "days", "var", "rule_on", "mqtt_up", "any", "not", NULL};
static const uint8_t s_cb[] = {AU_BLK_ZB, AU_BLK_ZB, AU_BLK_BLE, 0, 0, 0, 0, AU_BLK_MQTT, 0, 0};
static const char *const s_at[] = {"zb", "ir", "ble", "mqtt", "radio_reset", "wait", "var", "rule", "log", "restart", NULL};
static const uint8_t s_ab[] = {AU_BLK_ZB, AU_BLK_IR, AU_BLK_BLE, AU_BLK_MQTT, AU_BLK_RADIO, 0, 0, 0, 0, AU_BLK_SYS};
static const char *const s_updown[] = {"up", "down", NULL};

static int ptrig(pc_t *c, const cJSON *o, int x)
{
    static const char *const av[] = {"online", "offline", "joined", "left", NULL};
    static const char *const ev[] = {"info", "fw", NULL};
    int t = gtag(c, o, "t", s_tt, s_tb);
    if (t < 0) return 0;
    au_node_t *n = &c->nd[x];
    n->tag = (uint8_t)(T_ZB + t);
    switch (n->tag) {
    case T_ZB:
    case T_ZBACT:
        if (!gdev(c, o, 0, n) || !gstr(c, o, "key", 23, n->tag == T_ZB, &n->s1, AU_E_FIELD)) return 0;
        if (!n->s1 && !pstr(c, "action", &n->s1)) return 0;
        n->kh = autos_hash(c->pool + n->s1);
        if (!gcmp(c, o, n)) return 0;
        break;
    case T_ZBAV: if (!gdev(c, o, 0, n) || !genum(c, o, "state", av, -1, &n->b1)) return 0; break;
    case T_BLE:
        if (!gmac(c, o, n) || !gu8(c, o, "prop", 0, 255, REQ, &n->prop) || !gu8(c, o, "inst", 0, 255, 1, &n->inst) ||
            !gcmp(c, o, n))
            return 0;
        break;
    case T_IR:
        if (!gstr(c, o, "preset", 23, 0, &n->s1, AU_E_FIELD)) return 0;
        if (!n->s1 && (!gstr(c, o, "proto", 15, 1, &n->s3, AU_E_FIELD) || !gstr(c, o, "code", 31, 0, &n->s2, AU_E_FIELD)))
            return 0;
        break;
    case T_RADIO: if (!gu8(c, o, "uart", 0, 2, 0, &n->b1) || !genum(c, o, "ev", ev, 0, &n->b2)) return 0; break;
    case T_MQTT:
        if (!gstr(c, o, "topic", c->l->topic, 1, &n->s1, AU_E_LIMIT) || !gstr(c, o, "key", 23, 0, &n->s3, AU_E_FIELD) ||
            !gcmp(c, o, n))
            return 0;
        n->b1 = (uint8_t)c->nmq++;
        break;
    case T_TIME: if (!gtime(c, o, "at", "off", &n->n) || !gu8(c, o, "days", 1, 127, 127, &n->b1)) return 0; break;
    case T_EVERY: if (!gint(c, o, "s", AU_EVERY_MIN_S, 86400, REQ, &n->n)) return 0; break;
    case T_NET:
    case T_MQTTC: if (!genum(c, o, "state", s_updown, -1, &n->b1)) return 0; break;
    case T_HEAP: if (!gint(c, o, "lt", 1, 0x7fffffffL, REQ, &n->n)) return 0; break;
    case T_RULE: if (!gu8(c, o, "id", 1, 255, REQ, &n->b1)) return 0; break;
    default: break;
    }
    if (item(o, "for")) {
        if (n->tag != T_ZB && n->tag != T_BLE) return fail(c, AU_E_FIELD, "for", "zb/ble triggers only");
        if (!gint(c, o, "for", 1, 86400, REQ, &n->n2)) return 0;
    }
    return 1;
}

static int pcond(pc_t *c, const cJSON *o, int x, int depth)
{
    int t = gtag(c, o, "c", s_ct, s_cb);
    if (t < 0) return 0;
    au_node_t *n = &c->nd[x];
    n->tag = (uint8_t)(C_ZB + t);
    switch (n->tag) {
    case C_ZB:
        if (!gdev(c, o, 0, n) || !gstr(c, o, "key", 23, 1, &n->s1, AU_E_FIELD) || !gcmp(c, o, n)) return 0;
        break;
    case C_ZBON: if (!gdev(c, o, 0, n) || !gbool(c, o, "online", 1, &n->b1)) return 0; break;
    case C_BLE:
        if (!gmac(c, o, n) || !gu8(c, o, "prop", 0, 255, REQ, &n->prop) || !gu8(c, o, "inst", 0, 255, 1, &n->inst) ||
            !gcmp(c, o, n) || !gint(c, o, "max_age", 0, 86400, 0, &n->n2))
            return 0;
        break;
    case C_TIME: if (!gtime(c, o, "from", "from_off", &n->n) || !gtime(c, o, "to", "to_off", &n->n2)) return 0; break;
    case C_DAYS: if (!gu8(c, o, "days", 0, 127, REQ, &n->b1)) return 0; break;
    case C_VAR: if (!gvname(c, o, &n->s1) || !gcmp(c, &*o, &c->nd[x])) return 0; break;
    case C_RULEON: if (!gu8(c, o, "id", 1, 255, REQ, &n->b1) || !gbool(c, o, "on", 1, &n->b2)) return 0; break;
    case C_MQTTUP: if (!gbool(c, o, "up", 1, &n->b1)) return 0; break;
    case C_ANY:
    case C_NOT: {
        cJSON *of = item(o, "of");
        int any = n->tag == C_ANY, cnt = any ? cJSON_GetArraySize(of) : 1;
        if (!of) return fail(c, AU_E_FIELD, "of", "missing");
        if (depth >= 2 || (any && depth)) return fail(c, AU_E_FIELD, "c", "nesting too deep");
        if (any ? !cJSON_IsArray(of) : !cJSON_IsObject(of)) return fail(c, AU_E_TYPE, "of", any ? "array expected" : "object expected");
        if (cnt < 1 || cnt > 4) return fail(c, AU_E_LIMIT, "of", "1-4 conditions");
        int f = reserve(c, cnt);
        if (f < 0) return 0;
        c->nd[x].n = f;
        c->nd[x].b1 = (uint8_t)cnt;
        size_t pl = strlen(c->path);
        for (int k = 0; k < cnt; k++) {
            if (any) snprintf(c->path + pl, sizeof c->path - pl, ".of[%d]", k);
            else snprintf(c->path + pl, sizeof c->path - pl, ".of");
            if (!pcond(c, any ? cJSON_GetArrayItem(of, k) : of, f + k, depth + 1)) return 0;
            c->path[pl] = 0;
        }
        break;
    }
    default: break;
    }
    return 1;
}

static int pact(pc_t *c, const cJSON *o, int x)
{
    int t = gtag(c, o, "a", s_at, s_ab);
    if (t < 0) return 0;
    au_node_t *n = &c->nd[x];
    n->tag = (uint8_t)(A_ZB + t);
    switch (n->tag) {
    case A_ZB:
        if (!gdev(c, o, 1, n) || !gu8(c, o, "ep", 0, 255, 0, &n->b2) || !gobj(c, o, "set", 1, &c->nd[x].s2)) return 0;
        break;
    case A_IR:
        if (!gstr(c, o, "preset", 23, 0, &n->s1, AU_E_FIELD)) return 0;
        if (!n->s1 && !gobj(c, o, "code", 1, &c->nd[x].s2)) return 0;
        break;
    case A_BLE: if (!gstr(c, o, "cmd", 23, 1, &n->s1, AU_E_FIELD) || !gobj(c, o, "json", 0, &c->nd[x].s2)) return 0; break;
    case A_MQTT:
        if (!gstr(c, o, "topic", c->l->topic, 1, &n->s1, AU_E_LIMIT) ||
            !gstr(c, o, "payload", c->l->payload, 0, &n->s2, AU_E_LIMIT) || !gbool(c, o, "retain", 0, &n->b1) ||
            !gu8(c, o, "qos", 0, 1, 0, &n->b2))
            return 0;
        break;
    case A_RRESET: if (!gu8(c, o, "uart", 1, 2, REQ, &n->b1)) return 0; break;
    case A_WAIT: if (!gint(c, o, "s", 1, AU_WAIT_MAX_S, REQ, &n->n)) return 0; break;
    case A_VAR: {
        cJSON *s = item(o, "set"), *a = item(o, "add");
        if (!gvname(c, o, &n->s1)) return 0;
        if (!s == !a) return fail(c, AU_E_FIELD, "set", "set or add");
        if (a) {
            if (!cJSON_IsNumber(a)) return fail(c, AU_E_TYPE, "add", "number expected");
            n->f = (float)a->valuedouble;
            n->b1 = 1;
        } else {
            char b[24];
            const char *v = b;
            if (cJSON_IsString(s)) {
                if (strlen(s->valuestring) > c->l->payload) return fail(c, AU_E_LIMIT, "set", "too long");
                v = s->valuestring;
            } else if (cJSON_IsNumber(s)) snprintf(b, sizeof b, "%g", s->valuedouble);
            else if (cJSON_IsBool(s)) strcpy(b, cJSON_IsTrue(s) ? "true" : "false");
            else return fail(c, AU_E_TYPE, "set", "literal expected");
            if (!pstr(c, v, &n->s2)) return 0;
        }
        break;
    }
    case A_RULE: {
        cJSON *on = item(o, "on");
        if (!gu8(c, o, "id", 1, 255, REQ, &n->b1)) return 0;
        if (!on) return fail(c, AU_E_FIELD, "on", "missing");
        if (cJSON_IsBool(on)) n->b2 = cJSON_IsTrue(on);
        else if (cJSON_IsString(on) && !strcmp(on->valuestring, "toggle")) n->b2 = 2;
        else return fail(c, cJSON_IsString(on) ? AU_E_FIELD : AU_E_TYPE, "on", "true, false or toggle");
        break;
    }
    case A_LOG: if (!gstr(c, o, "text", 96, 1, &n->s1, AU_E_FIELD)) return 0; break;
    default: break;
    }
    return 1;
}

static int plist(pc_t *c, const cJSON *o, const char *k, int min, int max, int kind, uint16_t *first, uint8_t *cnt)
{
    cJSON *a = item(o, k);
    if (!a) return min ? fail(c, AU_E_FIELD, k, "missing") : 1;
    if (!cJSON_IsArray(a)) return fail(c, AU_E_TYPE, k, "array expected");
    int n = cJSON_GetArraySize(a);
    if (n > max) return fail(c, AU_E_LIMIT, k, "too many blocks");
    if (n < min) return fail(c, AU_E_FIELD, k, "empty");
    int f = reserve(c, n);
    if (f < 0) return 0;
    *first = (uint16_t)f;
    *cnt = (uint8_t)n;
    size_t pl = strlen(c->path);
    for (int j = 0; j < n; j++) {
        cJSON *b = cJSON_GetArrayItem(a, j);
        snprintf(c->path + pl, sizeof c->path - pl, ".%s[%d]", k, j);
        if (!(kind == 0 ? ptrig(c, b, f + j) : kind == 1 ? pcond(c, b, f + j, 0) : pact(c, b, f + j))) return 0;
        c->path[pl] = 0;
    }
    return 1;
}

static int prule(pc_t *c, const cJSON *o, au_rule_t *r, int i)
{
    static const char *const modes[] = {"single", "restart", "queued", NULL};
    snprintf(c->path, sizeof c->path, "rules[%d]", i);
    if (!cJSON_IsObject(o)) return fail(c, AU_E_TYPE, NULL, "object expected");
    if (!gu8(c, o, "id", 1, 255, REQ, &r->id) || !gstr(c, o, "name", AU_NAME_MAX, 0, &r->name, AU_E_FIELD) ||
        !gbool(c, o, "on", 1, &r->on) || !genum(c, o, "mode", modes, M_RESTART, &r->mode))
        return 0;
    for (int j = 0; j < i; j++)
        if (r[j - i].id == r->id) return fail(c, AU_E_DUP_ID, "id", "duplicate id");
    r->pslot = r->mode == M_QUEUED ? (uint8_t)c->npend++ : 0xFF;
    const au_limits_t *l = c->l;
    return plist(c, o, "when", 1, l->trig, 0, &r->t0, &r->nt) && plist(c, o, "if", 0, l->cond, 1, &r->c0, &r->nc) &&
           plist(c, o, "do", 1, l->act, 2, &r->a0, &r->na) && plist(c, o, "else", 0, l->els, 2, &r->e0, &r->ne);
}

au_set_t *autos_compile(const char *json, size_t n, const au_limits_t *l, uint32_t blocks_mask, au_err_t *err)
{
    au_err_t dummy;
    pc_t c;
    au_rule_t *rs = NULL;
    au_set_t *s = NULL;
    cJSON *root = NULL, *ra = NULL;
    int nr = 0;
    if (!err) err = &dummy;
    memset(err, 0, sizeof *err);
    memset(&c, 0, sizeof c);
    c.l = l;
    c.e = err;
    c.mask = blocks_mask;
#if !XZG_AUTOS_ZB
    c.mask &= ~AU_BLK_ZB;
#endif
    if (n > l->file) { fail(&c, AU_E_LIMIT, NULL, "file too big"); return NULL; }
    if (n) {
        root = cJSON_ParseWithLength(json, n);
        if (!root || !cJSON_IsObject(root)) { fail(&c, AU_E_JSON, NULL, "bad JSON"); goto out; }
        cJSON *v = item(root, "v");
        ra = item(root, "rules");
        if ((v || ra) && !(cJSON_IsNumber(v) && v->valuedouble == 1)) { fail(&c, AU_E_VERSION, "v", "v must be 1"); goto out; }
        if (ra && !cJSON_IsArray(ra)) { fail(&c, AU_E_TYPE, "rules", "array expected"); goto out; }
        nr = cJSON_GetArraySize(ra);
        if (nr > l->rules) { fail(&c, AU_E_LIMIT, "rules", "too many rules"); goto out; }
    }
    c.pool = malloc(l->pool ? l->pool : 1);
    rs = calloc((size_t)(nr ? nr : 1), sizeof *rs);
    if (!c.pool || !rs) { fail(&c, AU_E_NOMEM, NULL, "no memory"); goto out; }
    c.pool[0] = 0;
    c.np = 1;
    for (int i = 0; i < nr; i++)
        if (!prule(&c, cJSON_GetArrayItem(ra, i), &rs[i], i)) goto out;
    size_t sz = sizeof *s + (size_t)nr * sizeof *rs + (size_t)c.nn * sizeof *c.nd + (size_t)c.npend * sizeof(au_event_t) + (size_t)c.np;
    s = malloc(sz);
    if (!s) { c.path[0] = 0; fail(&c, AU_E_NOMEM, NULL, "no memory"); goto out; }
    s->nr = (uint16_t)nr;
    s->nn = (uint16_t)c.nn;
    s->npend = (uint16_t)c.npend;
    s->payload = l->payload;
    s->r = (au_rule_t *)(s + 1);
    s->nd = (au_node_t *)(s->r + nr);
    s->pev = (au_event_t *)(s->nd + c.nn);
    s->pool = (char *)(s->pev + c.npend);
    memcpy(s->r, rs, (size_t)nr * sizeof *rs);
    if (c.nn) memcpy(s->nd, c.nd, (size_t)c.nn * sizeof *c.nd);
    memcpy(s->pool, c.pool, (size_t)c.np);
out:
    cJSON_Delete(root);
    free(c.nd);
    free(c.pool);
    free(rs);
    return err->code ? (free(s), NULL) : s;
}

void autos_free(au_set_t *s) { free(s); }
int autos_rule_count(const au_set_t *s) { return s ? s->nr : 0; }

static const uint8_t s_kind[] = {0, AU_K_VALUE, AU_K_ACTION, AU_K_ONLINE, AU_K_NET, AU_K_VALUE, AU_K_IR, AU_K_RADIO_INFO,
                                 AU_K_MQTT_MSG, 0, 0, AU_K_BOOT, AU_K_NET_UP, AU_K_MQTT_UP, AU_K_HEAP, 0};

uint32_t autos_subs(const au_set_t *s)
{
    uint32_t m = 0;
    for (int i = 0; s && i < s->nn; i++) {
        const au_node_t *n = &s->nd[i];
        if (n->tag <= T_RULE && s_kind[n->tag]) {
            int add = (n->tag == T_ZBAV || n->tag == T_RADIO || n->tag == T_NET || n->tag == T_MQTTC)
                          ? (n->tag == T_RADIO ? n->b2 : n->b1) : 0;
            m |= 1u << (s_kind[n->tag] + add);
        } else if (n->tag == C_ZBON)
            m |= 1u << AU_K_ONLINE | 1u << AU_K_OFFLINE | 1u << AU_K_JOINED | 1u << AU_K_LEFT;
    }
    return m;
}

int autos_devs(const au_set_t *s, uint64_t *out, int max)
{
    int cnt = 0;
    for (int i = 0; s && i < s->nn; i++) {
        const au_node_t *n = &s->nd[i];
        if (!n->dev || (n->flag & NF_GRP) || n->tag >= A_ZB + 1) continue;   // zb/ble triggers, conditions, zb action
        int j = 0;
        if (cnt <= max) {
            while (j < cnt && j < max && out[j] < n->dev) j++;
            if (j < cnt && j < max && out[j] == n->dev) continue;
            if (cnt < max) {
                memmove(&out[j + 1], &out[j], (size_t)(cnt - j) * sizeof *out);
                out[j] = n->dev;
            }
        }
        cnt++;   // above max the count may include duplicates; it only signals "too many"
    }
    return cnt;
}

int autos_mqtt_filters(const au_set_t *s, au_mqtt_filter_t *out, int max)
{
    int cnt = 0;
    for (int i = 0; s && i < s->nn; i++) {
        const au_node_t *n = &s->nd[i];
        if (n->tag != T_MQTT) continue;
        if (n->b1 < max) {
            out[n->b1].topic = s->pool + n->s1;
            out[n->b1].key = n->s3 ? s->pool + n->s3 : NULL;
        }
        cnt++;
    }
    return cnt;
}

uint16_t autos_hash(const char *key)
{
    uint32_t h = 2166136261u;
    for (; key && *key; key++)
        h = (h ^ (uint8_t)*key) * 16777619u;
    return (uint16_t)(h ^ (h >> 16));
}

bool autos_topic_match(const char *f, const char *t)
{
    if (!f || !t) return false;
    for (;;) {
        if (*f == '#') return true;
        if (*f == '+') {
            f++;
            while (*t && *t != '/') t++;
        } else if (!*f || !*t) {
            return (!*f && !*t) || (!*t && f[0] == '/' && f[1] == '#' && !f[2]);
        } else if (*f++ != *t++)
            return false;
    }
}

bool autos_json_field(const char *json, size_t n, const char *key, char *out, size_t outn)
{
    bool ok = false;
    if (out && outn) *out = 0;
    cJSON *r = json && n ? cJSON_ParseWithLength(json, n) : NULL;
    cJSON *i = r && key ? item(r, key) : NULL;
    char *s = i ? cJSON_PrintUnformatted(i) : NULL;
    if (s && out && outn) {
        snprintf(out, outn, "%s", s);
        ok = true;
    }
    cJSON_free(s);
    cJSON_Delete(r);
    return ok;
}
