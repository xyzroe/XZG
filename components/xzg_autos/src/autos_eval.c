// autos_eval.c - matching, conditions, action runner, wait/mode state machine, deadlines, status (A1).
// Auto task only. No allocation: all run state lives in the compiled set or in the statics below.
#include <stdio.h>
#include <stdlib.h>
#include "autos_priv.h"

const autos_port_t *au_port;
au_set_t *au_S;
#define S au_S
#define P au_port

static struct { uint64_t dev; uint8_t on; } s_av[8];   // zb availability cache
static uint8_t s_avn;
static struct { char name[12]; char val[16]; } s_var[AU_VARS];
static uint32_t s_min;                                  // last processed wall minute
static char s_buf[260], s_top[260];

static const char *const s_ename[] = {"", "err:unsupported", "err:refused", "err:limit"};

static uint32_t now(void) { return P->now_ms ? P->now_ms() : 0; }

static bool num(const char *v, float *x)
{
    char t[32], *e;
    size_t n = strlen(v);
    if (n >= 2 && v[0] == '"' && v[n - 1] == '"') {   // "21.0" compares as number too
        if (n - 2 >= sizeof t) return false;
        memcpy(t, v + 1, n - 2);
        t[n - 2] = 0;
        v = t;
    }
    if (!*v) return false;
    *x = strtof(v, &e);
    return !*e;
}

// trig: no comparator = chg (val != old when old known)
static bool cmp_ok(const au_node_t *n, const char *v, const char *old)
{
    float x, o;
    bool isn = num(v, &x);
    switch (n->cmp) {
    case CM_EQ:
    case CM_NE: {
        bool eq = n->numlit ? (isn && x == n->f) : !strcmp(v, AU_P(n->s2));
        return n->cmp == CM_EQ ? eq : !eq;
    }
    case CM_LT: return isn && x < n->f;
    case CM_GT: return isn && x > n->f;
    case CM_LE: return isn && x <= n->f;
    case CM_GE: return isn && x >= n->f;
    case CM_CROSS:
        if (!isn || !old || !num(old, &o)) return false;
        return (n->dir != 2 && o < n->f && x >= n->f) || (n->dir != 1 && o >= n->f && x < n->f);
    default: return !old || !*old || strcmp(v, old);
    }
}

// value still holds at `for` expiry (cross: on the side it crossed to)
static bool cmp_hold(const au_node_t *n, const char *v)
{
    float x;
    if (n->cmp == CM_CROSS) return num(v, &x) && (n->dir == 2 ? x < n->f : x >= n->f);
    return n->cmp == CM_NONE || n->cmp == CM_CHG || cmp_ok(n, v, NULL);
}

static au_rule_t *rule_by_id(uint8_t id)
{
    for (int i = 0; S && i < S->nr; i++)
        if (S->r[i].id == id) return &S->r[i];
    return NULL;
}

static int var_find(const char *name)
{
    for (int i = 0; i < AU_VARS; i++)
        if (s_var[i].name[0] && !strcmp(s_var[i].name, name)) return i;
    return -1;
}

static const char *unq(const char *v, char *b, size_t n)   // JSON literal -> text without string quotes
{
    size_t l = strlen(v);
    if (l < 2 || v[0] != '"' || v[l - 1] != '"') return v;
    snprintf(b, n, "%.*s", (int)(l - 2), v + 1);
    return b;
}

static void devtxt(const au_event_t *e, char *b, size_t n)
{
    if (e->src == AU_SRC_BLE) {
        uint64_t d = e->dev;
        snprintf(b, n, "%02x:%02x:%02x:%02x:%02x:%02x", (int)(d >> 40 & 255), (int)(d >> 32 & 255), (int)(d >> 24 & 255),
                 (int)(d >> 16 & 255), (int)(d >> 8 & 255), (int)(d & 255));
    } else
        snprintf(b, n, "0x%016llx", (unsigned long long)e->dev);
}

static const char *tpl(const char *t, const au_event_t *e)
{
    size_t cap = S->payload + 1u < sizeof s_buf ? S->payload + 1u : sizeof s_buf, o = 0;
    char tmp[34], name[24];
    while (*t && o + 1 < cap) {
        const char *end = t[0] == '{' && t[1] == '{' ? strstr(t + 2, "}}") : NULL;
        const char *v = NULL;
        if (end && end - t - 2 < (int)sizeof name) {
            snprintf(name, sizeof name, "%.*s", (int)(end - t - 2), t + 2);
            if (!strcmp(name, "val")) v = unq(e->val, tmp, sizeof tmp);
            else if (!strcmp(name, "old")) v = unq(e->old, tmp, sizeof tmp);
            else if (!strcmp(name, "key")) v = e->key;
            else if (!strcmp(name, "dev")) { devtxt(e, tmp, sizeof tmp); v = tmp; }
            else if (!strncmp(name, "var.", 4)) {
                int i = var_find(name + 4);
                v = i < 0 ? "" : unq(s_var[i].val, tmp, sizeof tmp);
            }
        }
        if (v) {
            while (*v && o + 1 < cap) s_buf[o++] = *v++;
            t = end + 2;
        } else
            s_buf[o++] = *t++;
    }
    s_buf[o] = 0;
    return s_buf;
}

static void av_update(const au_event_t *e)
{
    int i;
    for (i = 0; i < s_avn && s_av[i].dev != e->dev; i++) {}
    if (i == s_avn) {
        if (s_avn < 8) s_avn++;
        else memmove(s_av, s_av + 1, sizeof s_av - sizeof s_av[0]), i = 7;
    }
    s_av[i].dev = e->dev;
    s_av[i].on = e->kind == AU_K_ONLINE || e->kind == AU_K_JOINED;
}

/* ---------------------------------------------------------------- conditions */

static bool cond(const au_node_t *n)
{
    char b[32];
    uint32_t age = 0;
    struct tm lt;
    uint32_t ep;
    switch (n->tag) {
    case C_ZB: return P->zb_get && P->zb_get(n->dev, AU_P(n->s1), b, sizeof b, &age) && cmp_hold(n, b);
    case C_ZBON:
        for (int i = 0; i < s_avn; i++)
            if (s_av[i].dev == n->dev) return s_av[i].on == n->b1;
        return (P->zb_get && P->zb_get(n->dev, "", b, sizeof b, &age) && age < 3600) == n->b1;
    case C_BLE: {
        float v;
        if (!P->ble_get || !P->ble_get(n->dev, n->prop, n->inst, &v, &age) || (n->n2 && age > (uint32_t)n->n2)) return false;
        snprintf(b, sizeof b, "%g", (double)v);
        return cmp_hold(n, b);
    }
    case C_TIME: return P->wall && P->wall(&lt, &ep) && au_window(n->n, n->n2, &lt, ep);
    case C_DAYS: return P->wall && P->wall(&lt, &ep) && (au_daybit(&lt) & n->b1);
    case C_VAR: {
        int i = var_find(AU_P(n->s1));
        return i >= 0 && cmp_hold(n, s_var[i].val);
    }
    case C_RULEON: {
        au_rule_t *r = rule_by_id(n->b1);
        return (r && r->on) == n->b2;
    }
    case C_MQTTUP: return (P->mqtt_up && P->mqtt_up()) == n->b1;
    case C_ANY:
        for (int i = 0; i < n->b1; i++)
            if (cond(&S->nd[n->n + i])) return true;
        return false;
    case C_NOT: return !cond(&S->nd[n->n]);
    default: return false;
    }
}

/* ---------------------------------------------------------------- actions */

static int var_store(const char *name, const char *text)
{
    int i = var_find(name);
    for (int j = 0; i < 0 && j < AU_VARS; j++)
        if (!s_var[j].name[0]) { i = j; snprintf(s_var[i].name, sizeof s_var[i].name, "%s", name); }
    if (i < 0) return E_LIMIT;
    float x;
    if (num(text, &x) && text[0] != '"') snprintf(s_var[i].val, sizeof s_var[i].val, "%s", text);
    else if (!strcmp(text, "true") || !strcmp(text, "false") || text[0] == '"') snprintf(s_var[i].val, sizeof s_var[i].val, "%s", text);
    else snprintf(s_var[i].val, sizeof s_var[i].val, "\"%.13s\"", text);
    return E_NONE;
}

static int act(au_rule_t *r, const au_node_t *n)
{
    int rc = -1;
    switch (n->tag) {
    case A_ZB: {
        uint64_t d = n->dev;
        if (!P->zb_set) return E_UNSUP;
        if (n->flag & NF_GRP) d = P->zb_group ? P->zb_group((uint16_t)n->dev) : 0;
        if (d) rc = P->zb_set(d, n->b2, tpl(AU_P(n->s2), &r->ev));
        break;
    }
    case A_IR:
        if (!P->ir_cmd) return E_UNSUP;
        rc = n->s1 ? P->ir_cmd(AU_P(n->s1), NULL, 0) : P->ir_cmd("send", AU_P(n->s2), (int)strlen(AU_P(n->s2)));
        break;
    case A_BLE:
        if (!P->ble_cmd) return E_UNSUP;
        rc = P->ble_cmd(AU_P(n->s1), AU_P(n->s2), (int)strlen(AU_P(n->s2)));
        break;
    case A_MQTT: {
        const char *t = AU_P(n->s1), *base = P->mqtt_base ? P->mqtt_base() : NULL;
        if (!P->mqtt_pub) return E_UNSUP;
        if (t[0] == '~' && t[1] == '/') {
            if (!base || !*base) return E_REFUSED;
            snprintf(s_top, sizeof s_top, "%s/%s", base, t + 2);
            t = s_top;
        }
        rc = P->mqtt_pub(t, tpl(AU_P(n->s2), &r->ev), n->b2, n->b1);
        break;
    }
    case A_RRESET:
        if (!P->radio_reset) return E_UNSUP;
        rc = P->radio_reset(n->b1);
        break;
    case A_VAR:
        if (n->b1) {
            int i = var_find(AU_P(n->s1));
            float x = 0;
            char b[16];
            if (i >= 0) num(s_var[i].val, &x);
            snprintf(b, sizeof b, "%g", (double)(x + n->f));
            return var_store(AU_P(n->s1), b);
        }
        return var_store(AU_P(n->s1), tpl(AU_P(n->s2), &r->ev));
    case A_RULE: {
        au_rule_t *q = rule_by_id(n->b1);
        if (!q) return E_REFUSED;
        autos_engine_enable(n->b1, n->b2 == 2 ? !q->on : n->b2);
        return E_NONE;
    }
    case A_LOG:
        if (P->log) P->log(r->id, tpl(AU_P(n->s1), &r->ev));
        return E_NONE;
    case A_RESTART:
        if (!P->restart) return E_UNSUP;
        rc = P->restart();
        break;
    default: return E_UNSUP;
    }
    return rc < 0 ? E_REFUSED : E_NONE;
}

/* ---------------------------------------------------------------- run state machine */

static void start(au_rule_t *r, const au_event_t *e, int depth, bool force);

static void finish(au_rule_t *r, const char *res, int depth)
{
    snprintf(r->res, sizeof r->res, "%s", res);
    r->run = 0;
    if (P->state) P->state(r->id, r->res);
    if (!strcmp(res, "ok") && depth < AU_CHAIN_MAX) {
        au_event_t ce;
        memset(&ce, 0, sizeof ce);
        ce.src = AU_SRC_RULE;
        ce.kind = AU_K_RULE_DONE;
        ce.ep = r->id;
        ce.t = now();
        snprintf(ce.val, sizeof ce.val, "%u", r->id);
        for (int i = 0; i < S->nr; i++) {
            au_rule_t *q = &S->r[i];
            for (int j = 0; j < q->nt; j++) {
                const au_node_t *t = &S->nd[q->t0 + j];
                if (t->tag == T_RULE && t->b1 == r->id && q != r && q->on && !au_rate_block(q, ce.t)) {
                    if (q->run && q->mode == M_SINGLE) break;
                    start(q, &ce, depth + 1, false);
                    break;
                }
            }
        }
    }
    if (r->pend && !r->run && r->pslot != 0xFF) {
        r->pend--;
        start(r, &S->pev[r->pslot], 0, false);
    }
}

static void steps(au_rule_t *r, int depth)
{
    uint8_t cnt = r->run == 2 ? r->ne : r->na;
    uint16_t base = r->run == 2 ? r->e0 : r->a0;
    if (P->running) P->running(r->id);
    while (r->run && r->step < cnt) {
        const au_node_t *n = &S->nd[base + r->step++];
        if (n->tag == A_WAIT) {
            r->wait_dl = (now() + (uint32_t)n->n * 1000u);
            r->waiting = 1;
            if (P->running) P->running(0);
            return;
        }
        if (!au_cap_take(now())) continue;
        int e = act(r, n);
        if (e && !r->err) r->err = (uint8_t)e;
    }
    if (P->running) P->running(0);
    if (r->run) finish(r, r->err ? s_ename[r->err] : "ok", depth);
}

static void start(au_rule_t *r, const au_event_t *e, int depth, bool force)
{
    uint32_t ep = 0;
    struct tm lt;
    if (r->run) {
        if (!force && r->mode == M_QUEUED) {
            if (r->pend < 2) r->pend++;
            if (r->pslot != 0xFF) S->pev[r->pslot] = *e;
            return;
        }
        if (!force && r->mode == M_SINGLE) return;
        r->run = 0;   // restart (or manual run) aborts the current run
    }
    r->ev = *e;
    r->waiting = 0;
    r->step = 0;
    r->err = 0;
    r->run = 1;
    if (!force) {
        bool ok = true;
        for (int i = 0; ok && i < r->nc; i++) ok = cond(&S->nd[r->c0 + i]);
        if (!ok) {
            if (!r->ne) { r->run = 0; finish(r, "cond", AU_CHAIN_MAX); return; }
            r->run = 2;
        }
    }
    r->runs++;
    r->last = P->wall && P->wall(&lt, &ep) ? ep : 0;
    steps(r, depth);
}

static void fire(au_rule_t *r, const au_event_t *e)
{
    if (!r->on || au_rate_block(r, now())) return;
    start(r, e, 0, false);
}

/* ---------------------------------------------------------------- triggers */

static bool own_set(const au_rule_t *r, uint64_t dev)   // loop guard: this rule sets dev itself
{
    for (int i = 0; i < r->na + r->ne; i++) {
        const au_node_t *a = &S->nd[i < r->na ? r->a0 + i : r->e0 + i - r->na];
        if (a->tag == A_ZB && !(a->flag & NF_GRP) && a->dev == dev) return true;
    }
    return false;
}

static bool hit(const au_rule_t *r, au_node_t *n, const au_event_t *e)
{
    const char *old = e->old;
    char ob[20];
    switch (n->tag) {
    case T_ZB:
    case T_BLE:
        if (e->kind != AU_K_VALUE || e->dev != n->dev) return false;
        if (n->tag == T_ZB && (e->src != AU_SRC_ZB || e->key_h != n->kh || strcmp(e->key, AU_P(n->s1)))) return false;
        if (n->tag == T_BLE && (e->src != AU_SRC_BLE || e->prop != n->prop || e->inst != n->inst)) return false;
        if ((e->flags & AU_F_ORIGIN_AUTO) && own_set(r, e->dev)) return false;
        if (!cmp_ok(n, e->val, old)) {
            if (n->n2 && !cmp_hold(n, e->val)) n->flag &= (uint8_t)~NF_ARM;   // opposite value cancels `for`
            return false;
        }
        if (n->n2) {
            if (!(n->flag & NF_ARM)) { n->flag |= NF_ARM; n->rt = now() + (uint32_t)n->n2 * 1000u; }
            return false;
        }
        return true;
    case T_ZBACT:
        return e->src == AU_SRC_ZB && e->kind == AU_K_ACTION && e->dev == n->dev && e->key_h == n->kh &&
               !strcmp(e->key, AU_P(n->s1)) && (n->cmp == CM_NONE || cmp_ok(n, e->val, NULL));
    case T_ZBAV: return e->src == AU_SRC_ZB && e->kind == AU_K_ONLINE + n->b1 && e->dev == n->dev;
    case T_ZBNET: return e->src == AU_SRC_ZB && e->kind == AU_K_NET;
    case T_IR:
        if (e->kind != AU_K_IR) return false;
        if (n->s1) return !strcmp(e->key, AU_P(n->s1));
        for (const char *a = e->old, *b = AU_P(n->s3);; a++, b++) {
            if ((*a | 32) != (*b | 32)) return false;
            if (!*a) break;
        }
        if (!n->s2) return true;
        for (const char *a = e->val, *b = AU_P(n->s2);; a++, b++) {
            if ((*a | 32) != (*b | 32)) return false;
            if (!*a) return true;
        }
    case T_RADIO: return e->kind == AU_K_RADIO_INFO + n->b2 && (!n->b1 || n->b1 == e->ep);
    case T_MQTT:
        if (e->kind != AU_K_MQTT_MSG || e->ep != n->b1) return false;
        if (n->cmp == CM_CROSS) {
            bool had = n->flag & NF_LAST;
            float x;
            memcpy(&x, &n->rt, sizeof x);
            snprintf(ob, sizeof ob, "%g", (double)x);
            old = had ? ob : NULL;
            if (num(e->val, &x)) { memcpy(&n->rt, &x, sizeof x); n->flag |= NF_LAST; }
        } else
            old = NULL;
        return cmp_ok(n, e->val, old);
    case T_BOOT: return e->kind == AU_K_BOOT;
    case T_NET: return e->kind == AU_K_NET_UP + n->b1;
    case T_MQTTC: return e->kind == AU_K_MQTT_UP + n->b1;
    case T_HEAP: {
        long v;
        if (e->kind != AU_K_HEAP) return false;
        v = strtol(e->val, NULL, 10);
        if (v >= (long)n->n + 4096) n->flag &= (uint8_t)~NF_ARM;
        if (v >= n->n || (n->flag & NF_ARM)) return false;
        n->flag |= NF_ARM;
        return true;
    }
    default: return false;
    }
}

/* ---------------------------------------------------------------- public engine API */

void autos_engine_init(const autos_port_t *p) { P = p; memset(s_av, 0, sizeof s_av); s_avn = 0; }

void autos_engine_swap(au_set_t *s)
{
    uint32_t t = now();
    for (int i = 0; s && S && i < s->nr; i++) {
        au_rule_t *o = rule_by_id(s->r[i].id);
        if (o) {
            s->r[i].runs = o->runs;
            s->r[i].last = o->last;
            memcpy(s->r[i].res, o->res, sizeof o->res);
        }
    }
    for (int i = 0; s && i < s->nn; i++)
        if (s->nd[i].tag == T_EVERY) s->nd[i].rt = t + (uint32_t)s->nd[i].n * 1000u;
    if (P && P->running) P->running(0);
    autos_free(S);
    S = s;
}

void autos_engine_event(const au_event_t *e)
{
    if (!e) return;
    if (e->src == AU_SRC_ZB && e->kind >= AU_K_ONLINE && e->kind <= AU_K_LEFT) av_update(e);
    for (int i = 0; S && i < S->nr; i++) {
        au_rule_t *r = &S->r[i];
        if (!r->on) continue;
        for (int j = 0; j < r->nt; j++)
            if (hit(r, &S->nd[r->t0 + j], e)) { fire(r, e); break; }
    }
}

static bool due(uint32_t t, uint32_t dl) { return (int32_t)(t - dl) >= 0; }

uint32_t autos_engine_tick(uint32_t t)
{
    uint32_t next = 1000;
    struct tm lt;
    uint32_t ep = 0, stamp = 0;
    bool clk = S && P->wall && P->wall(&lt, &ep);
    if (clk && ep / 60 != s_min) stamp = s_min = ep / 60;
    for (int i = 0; S && i < S->nr; i++) {
        au_rule_t *r = &S->r[i];
        if (r->run && r->waiting) {
            if (due(t, r->wait_dl)) { r->waiting = 0; steps(r, 0); }
            else if (r->wait_dl - t < next) next = r->wait_dl - t;
        }
        for (int j = 0; j < r->nt; j++) {
            au_node_t *n = &S->nd[r->t0 + j];
            au_event_t e;
            bool go = false;
            memset(&e, 0, sizeof e);
            e.t = t;
            e.src = AU_SRC_TIME;
            e.kind = AU_K_TICK;
            if (n->tag == T_EVERY) {
                if (due(t, n->rt)) { n->rt = t + (uint32_t)n->n * 1000u; go = true; }
                else if (n->rt - t < next) next = n->rt - t;
            } else if (n->tag == T_TIME && stamp) {
                go = (au_daybit(&lt) & n->b1) && au_tod(n->n, &lt, ep) == lt.tm_hour * 60 + lt.tm_min;
            } else if (n->n2 && (n->flag & NF_ARM)) {   // `for`
                if (!due(t, n->rt)) { if (n->rt - t < next) next = n->rt - t; continue; }
                n->flag &= (uint8_t)~NF_ARM;
                e.dev = n->dev;
                if (n->tag == T_ZB) {
                    e.src = AU_SRC_ZB;
                    e.kind = AU_K_VALUE;
                    snprintf(e.key, sizeof e.key, "%s", AU_P(n->s1));
                    e.key_h = n->kh;
                    uint32_t age;
                    go = P->zb_get && P->zb_get(n->dev, e.key, e.val, sizeof e.val, &age) && cmp_hold(n, e.val);
                } else {
                    float v;
                    uint32_t age;
                    e.src = AU_SRC_BLE;
                    e.kind = AU_K_VALUE;
                    e.prop = n->prop;
                    e.inst = n->inst;
                    go = P->ble_get && P->ble_get(n->dev, n->prop, n->inst, &v, &age);
                    if (go) { snprintf(e.val, sizeof e.val, "%g", (double)v); go = cmp_hold(n, e.val); }
                }
            }
            if (go && r->on) { fire(r, &e); break; }
        }
    }
    return next ? next : 1;
}

bool autos_engine_run(uint8_t id)
{
    au_rule_t *r = rule_by_id(id);
    au_event_t e;
    if (!r) return false;
    memset(&e, 0, sizeof e);
    e.src = AU_SRC_SYS;
    e.t = now();
    start(r, &e, 0, true);
    return true;
}

bool autos_engine_enable(uint8_t id, bool on)
{
    au_rule_t *r = rule_by_id(id);
    if (!r) return false;
    r->on = on;
    r->off_until = 0;
    if (!on) { r->run = 0; r->pend = 0; r->waiting = 0; }
    if (P->save_enabled) P->save_enabled(id, on);
    return true;
}

uint32_t autos_engine_drops(void) { return au_drops; }

size_t autos_engine_status_json(char *out, size_t n)
{
    size_t o = 1;
    if (n < 3) { if (n) *out = 0; return 0; }
    out[0] = '[';
    for (int i = 0; S && i < S->nr; i++) {
        const au_rule_t *r = &S->r[i];
        char el[128], nm[52];
        size_t k = 0;
        for (const char *p = AU_P(r->name); *p && k + 3 < sizeof nm; p++) {
            if (*p == '"' || *p == '\\') nm[k++] = '\\';
            nm[k++] = (unsigned char)*p < 0x20 ? ' ' : *p;
        }
        nm[k] = 0;
        int l = snprintf(el, sizeof el, "%s{\"id\":%u,\"name\":\"%s\",\"on\":%s,\"runs\":%lu,\"last\":%lu,\"res\":\"%s\"}",
                         i ? "," : "", r->id, nm, r->on ? "true" : "false", (unsigned long)r->runs,
                         (unsigned long)r->last, r->res);
        if (l < 0 || o + (size_t)l + 2 > n) break;
        memcpy(out + o, el, (size_t)l);
        o += (size_t)l;
    }
    out[o++] = ']';
    out[o] = 0;
    return o;
}
