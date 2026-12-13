// IDF-free part of the library client: hash, index/description parser, warnings.
// Format: docs/ZIGBEE_INTERFACES.md §3.1/§3.2, docs/ZIGBEE_LIBRARY.md. Host-tested in tests/zigbee.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_lib.h"

// ---- allocator ----
static void *(*am)(size_t) = malloc;
static void (*af)(void *) = free;

void zb_fmt_set_alloc(void *(*malloc_fn)(size_t), void (*free_fn)(void *))
{
    am = malloc_fn ? malloc_fn : malloc;
    af = free_fn ? free_fn : free;
}

void *zb_fmt_alloc(size_t n)
{
    return am((n + 3u) & ~(size_t)3u);
}

void zb_fmt_free(void *p)
{
    af(p);
}

// ---- hash (D4) ----
uint32_t zb_lib_hash(const char *manuf, const char *model)
{
    uint32_t h = 2166136261u;
    for (const char *p = manuf; p && *p; p++) h = (h ^ (uint8_t)tolower((unsigned char)*p)) * 16777619u;
    h = (h ^ 0x1f) * 16777619u;
    for (const char *p = model; p && *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    return h;
}

uint32_t zb_lib_manuf_hash(const char *manuf)
{
    uint32_t h = 2166136261u;
    for (const char *p = manuf; p && *p; p++) h = (h ^ (uint8_t)tolower((unsigned char)*p)) * 16777619u;
    return h;
}

uint32_t zb_lib_text_hash(const char *text, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) h = (h ^ (uint8_t)text[i]) * 16777619u;
    return h;
}

void zb_lib_hash_str(uint32_t hash, char out[9])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) out[i] = hex[(hash >> (28 - 4 * i)) & 15];
    out[8] = 0;
}

int zb_fmt_hash_parse(const char *s, uint32_t *out)
{
    if (!s || !out || strlen(s) != 8) return ZB_FMT_E_ARG;
    uint32_t h = 0;
    for (int i = 0; i < 8; i++)
    {
        char c = s[i];
        uint8_t v;
        if (c >= '0' && c <= '9') v = (uint8_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (uint8_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = (uint8_t)(c - 'A' + 10);
        else return ZB_FMT_E_ARG;
        h = (h << 4) | v;
    }
    *out = h;
    return ZB_FMT_OK;
}

int zb_fmt_candidates(const char *manuf, const char *model, uint32_t out[3])
{
    int n = 0;
    if (out) out[n++] = zb_lib_hash(manuf, model);
    if (manuf && *manuf && model && *model)
    {
        if (out) out[n++] = zb_lib_hash(manuf, "");
        if (out) out[n++] = zb_lib_hash("", model);
    }
    return n;
}

// ---- index ----
static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

uint32_t *zb_fmt_index_load(const char *json, size_t len, int *schema, int *count)
{
    if (schema) *schema = 0;
    if (count) *count = 0;
    if (!json || !len) return NULL;
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return NULL;
    uint32_t *arr = NULL;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(root, "schema");
    const cJSON *h = cJSON_GetObjectItemCaseSensitive(root, "h");
    int sc = cJSON_IsNumber(s) ? s->valueint : 0;
    if (schema) *schema = sc;
    int total = cJSON_GetArraySize(h);
    if (sc > 0 && h && total > 0)
    {
        arr = zb_fmt_alloc((size_t)total * sizeof(uint32_t));
        if (arr)
        {
            int n = 0;
            for (const cJSON *it = h->child; it; it = it->next)
            {
                uint32_t v;
                if (cJSON_IsString(it) && zb_fmt_hash_parse(it->valuestring, &v) == ZB_FMT_OK) arr[n++] = v;
            }
            qsort(arr, (size_t)n, sizeof(uint32_t), cmp_u32);
            int u = 0;
            for (int i = 0; i < n; i++)                                  // unique
                if (u == 0 || arr[u - 1] != arr[i]) arr[u++] = arr[i];
            if (count) *count = u;
            if (u == 0) { zb_fmt_free(arr); arr = NULL; }
        }
    }
    cJSON_Delete(root);
    return arr;
}

bool zb_fmt_index_test(const uint32_t *sorted, int count, uint32_t hash)
{
    int lo = 0, hi = count - 1;
    while (sorted && lo <= hi)
    {
        int mid = (lo + hi) / 2;
        if (sorted[mid] == hash) return true;
        if (sorted[mid] < hash) lo = mid + 1; else hi = mid - 1;
    }
    return false;
}

static bool eq_ci(const char *a, const char *b);

// ---- v2 root / manufacturer file ----
uint32_t *zb_fmt_root_load(const char *json, size_t len, int *schema, int *count)
{
    if (schema) *schema = 0;
    if (count) *count = 0;
    if (!json || !len) return NULL;
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return NULL;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(root, "s"), *m = cJSON_GetObjectItemCaseSensitive(root, "m");
    int sc = cJSON_IsNumber(s) ? s->valueint : 0;
    if (schema) *schema = sc;
    uint32_t *arr = NULL;
    size_t ml = cJSON_IsString(m) ? strlen(m->valuestring) : 0;
    int total = (int)(ml / ZB_LIB_ROOT_HEX);
    if (sc == ZB_LIB_SCHEMA2 && total > 0 && ml % ZB_LIB_ROOT_HEX == 0 && (arr = zb_fmt_alloc((size_t)total * sizeof(uint32_t))))
    {
        int n = 0;
        for (int i = 0; i < total; i++)
        {
            char hx[9] = "00000000";
            memcpy(hx, m->valuestring + i * ZB_LIB_ROOT_HEX, ZB_LIB_ROOT_HEX);
            uint32_t v;
            if (zb_fmt_hash_parse(hx, &v) == ZB_FMT_OK) arr[n++] = v;
        }
        qsort(arr, (size_t)n, sizeof(uint32_t), cmp_u32);
        if (count) *count = n;
        if (!n) { zb_fmt_free(arr); arr = NULL; }
    }
    cJSON_Delete(root);
    return arr;
}

bool zb_fmt_root_test(const uint32_t *sorted, int count, uint32_t manuf_hash)
{
    uint32_t key = (manuf_hash >> (32 - 4 * ZB_LIB_ROOT_HEX)) << (32 - 4 * ZB_LIB_ROOT_HEX);
    return zb_fmt_index_test(sorted, count, key);
}

int zb_fmt_manuf_find(const char *json, size_t len, const char *manuf, const char *model, uint32_t *desc)
{
    cJSON *root = json && len ? cJSON_ParseWithLength(json, len) : NULL;
    if (!root) return ZB_FMT_E_JSON;
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(root, "n"), *l = cJSON_GetObjectItemCaseSensitive(root, "l");
    int r = ZB_FMT_E_JSON;
    if (cJSON_IsString(n) && cJSON_IsObject(l))
    {
        r = ZB_FMT_E_MISMATCH;
        if (eq_ci(n->valuestring, manuf)) // else: manufacturer hash collision
        {
            const cJSON *it = cJSON_GetObjectItemCaseSensitive(l, model ? model : "");
            r = cJSON_IsString(it) && zb_fmt_hash_parse(it->valuestring, desc) == ZB_FMT_OK ? ZB_FMT_OK : ZB_FMT_E_MISMATCH;
        }
    }
    cJSON_Delete(root);
    return r;
}

// ---- description ----
static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static bool eq_ci(const char *a, const char *b)
{
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b)
    {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++, b++;
    }
    return *a == *b;
}

// 1-item pseudo array around one scalar (no allocation, never deleted)
static const cJSON *wrap1(const cJSON *item, cJSON *tmp)
{
    memset(tmp, 0, sizeof(*tmp));
    tmp->child = (cJSON *)item;
    return tmp;
}

// "e"/"p"/"a": [{"ep":1,"n":["a","b"]}, ...] or ["name", ...]. out == NULL: count only.
// Returns the number of valid (ep, name) pairs; pairs beyond ZB_LIB_MAX_REF set *trunc.
static int parse_refs(const cJSON *arr, uint8_t def_ep, zb_lib_ref_t *out, uint16_t *bad, bool *trunc)
{
    int total = 0;
    const cJSON *it = arr ? arr->child : NULL;         // a bare string counts as a 1-item list
    if (cJSON_IsString(arr)) it = arr;
    for (; it; it = it->next)
    {
        uint8_t ep = def_ep;
        const cJSON *names = it;
        if (cJSON_IsObject(it))
        {
            const cJSON *e = cJSON_GetObjectItemCaseSensitive(it, "ep");
            if (cJSON_IsNumber(e) && e->valuedouble >= 1 && e->valuedouble <= 254) ep = (uint8_t)e->valueint;
            else if (e && !cJSON_IsNull(e)) { if (bad) *bad |= 1; continue; }
            names = cJSON_GetObjectItemCaseSensitive(it, "n");
            if (!names) names = cJSON_GetObjectItemCaseSensitive(it, "x");   // §3.1: exposes use "x"
        }
        if (cJSON_IsString(names))
        {
            if (!names->valuestring || !names->valuestring[0] || strlen(names->valuestring) > ZB_LIB_NAME_MAX)
            {
                if (bad) *bad |= 1;
                continue;
            }
            if (total >= ZB_LIB_MAX_REF) { if (trunc) *trunc = true; total++; continue; }
            if (out)
            {
                out[total].ep = ep;
                copy_str(out[total].name, sizeof(out[total].name), names->valuestring);
            }
            total++;
            continue;
        }
        if (!cJSON_IsArray(names)) { if (bad) *bad |= 1; continue; }
        for (const cJSON *nm = names->child; nm; nm = nm->next)
        {
            if (!cJSON_IsString(nm) || !nm->valuestring || !nm->valuestring[0] || strlen(nm->valuestring) > ZB_LIB_NAME_MAX)
            {
                if (bad) *bad |= 1;
                continue;
            }
            if (total >= ZB_LIB_MAX_REF) { if (trunc) *trunc = true; total++; continue; }
            if (out)
            {
                out[total].ep = ep;
                copy_str(out[total].name, sizeof(out[total].name), nm->valuestring);
            }
            total++;
        }
    }
    return total > ZB_LIB_MAX_REF ? ZB_LIB_MAX_REF : total;
}

// "b": [{"ep":1,"c":[6,2820]}, {"ep":2,"c":6}, 6, ...]. Returns the number of valid entries.
static int parse_binds(const cJSON *arr, uint8_t def_ep, zb_lib_bind_t *out, uint16_t *bad, bool *trunc)
{
    int total = 0;
    cJSON tmp;
    const cJSON *it = arr ? arr->child : NULL;         // "b":6 counts as a 1-item list
    if (cJSON_IsNumber(arr)) it = arr;
    for (; it; it = it->next)
    {
        uint8_t ep = def_ep;
        const cJSON *cs = it;
        if (cJSON_IsObject(it))
        {
            const cJSON *e = cJSON_GetObjectItemCaseSensitive(it, "ep");
            if (cJSON_IsNumber(e) && e->valuedouble >= 1 && e->valuedouble <= 254) ep = (uint8_t)e->valueint;
            else if (e && !cJSON_IsNull(e)) { if (bad) *bad |= 8; continue; }
            cs = cJSON_GetObjectItemCaseSensitive(it, "c");
        }
        if (!cJSON_IsArray(cs))                        // single value instead of a list
        {
            if (cJSON_IsNumber(cs)) cs = wrap1(cs, &tmp);
            else { if (bad) *bad |= 8; continue; }
        }
        for (const cJSON *c = cs->child; c; c = c->next)
        {
            double v = cJSON_IsNumber(c) ? c->valuedouble : -1;
            if (v < 0 || v > 0xffff || v != (double)(uint16_t)v) { if (bad) *bad |= 8; continue; }
            if (total >= ZB_LIB_MAX_BIND) { if (trunc) *trunc = true; total++; continue; }
            if (out) { out[total].ep = ep; out[total].c = (uint16_t)v; }
            total++;
        }
    }
    return total > ZB_LIB_MAX_BIND ? ZB_LIB_MAX_BIND : total;
}

// "r": [{"ep":1,"c":2820,"a":1291,"t":33,"min":10,"max":300,"ch":5}, ...]
static int parse_reps(const cJSON *arr, uint8_t def_ep, zb_lib_rep_t *out, uint16_t *bad, bool *trunc)
{
    int total = 0, skipped = 0;
    for (const cJSON *it = arr ? arr->child : NULL; it; it = it->next)
    {
        const cJSON *c = cJSON_GetObjectItemCaseSensitive(it, "c"), *a = cJSON_GetObjectItemCaseSensitive(it, "a");
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(it, "t"), *mn = cJSON_GetObjectItemCaseSensitive(it, "min");
        const cJSON *mx = cJSON_GetObjectItemCaseSensitive(it, "max"), *ch = cJSON_GetObjectItemCaseSensitive(it, "ch");
        const cJSON *e = cJSON_GetObjectItemCaseSensitive(it, "ep");
        uint8_t ep = def_ep;
        if (cJSON_IsNumber(e) && e->valuedouble >= 1 && e->valuedouble <= 254) ep = (uint8_t)e->valueint;
        else if (e && !cJSON_IsNull(e)) { if (bad) *bad |= 16; continue; }
        if (!cJSON_IsNumber(c) || !cJSON_IsNumber(a) || !cJSON_IsNumber(t) || c->valuedouble < 0 || c->valuedouble > 0xffff
            || a->valuedouble < 0 || a->valuedouble > 0xffff || t->valuedouble < 0 || t->valuedouble > 255)
        {
            if (bad) *bad |= 16;
            continue;
        }
        if (total + skipped >= ZB_LIB_MAX_REP) { if (trunc) *trunc = true; skipped++; continue; }
        if (out)
        {
            zb_lib_rep_t *r = &out[total++];
            r->ep = ep;
            r->c = (uint16_t)c->valuedouble;
            r->a = (uint16_t)a->valuedouble;
            r->t = (uint8_t)t->valuedouble;
            r->min = cJSON_IsNumber(mn) ? (uint16_t)mn->valueint : 0;
            r->max = cJSON_IsNumber(mx) ? (uint16_t)mx->valueint : 0xffff;
            r->ch = cJSON_IsNumber(ch) ? (int32_t)ch->valuedouble : 0;
        }
        else total++;
    }
    return total > ZB_LIB_MAX_REP ? ZB_LIB_MAX_REP : total;
}

zb_desc_t *zb_fmt_desc_parse(const char *json, size_t len, const char *manuf, const char *model, int *err_)
{
    if (err_) *err_ = ZB_FMT_E_JSON;
    if (!json || !len) return NULL;
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return NULL;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(root, "s");
    if (s && (!cJSON_IsNumber(s) || s->valueint != ZB_LIB_SCHEMA))
    {
        cJSON_Delete(root);
        if (err_) *err_ = ZB_FMT_E_SCHEMA;
        return NULL;
    }
    // v1 file: identity in "m"/"n"; v2 file (no "s"): identity is the matched manufacturer/model of the chain
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(root, "m"), *n = cJSON_GetObjectItemCaseSensitive(root, "n");
    const char *em = cJSON_IsString(m) ? m->valuestring : "", *en = cJSON_IsString(n) ? n->valuestring : "";
    if (!s)
    {
        em = manuf ? manuf : "";
        en = model ? model : "";
    }
    if (!em[0] && !en[0]) { cJSON_Delete(root); return NULL; }               // matches everything: not allowed
    if ((manuf && *manuf && em[0] && !eq_ci(em, manuf)) || (model && *model && en[0] && strcmp(en, model) != 0))
    {
        cJSON_Delete(root);
        if (err_) *err_ = ZB_FMT_E_MISMATCH;
        return NULL;
    }
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(root, "e"), *p = cJSON_GetObjectItemCaseSensitive(root, "p");
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, "a"), *b = cJSON_GetObjectItemCaseSensitive(root, "b");
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(root, "r");
    int ne = parse_refs(e, 1, NULL, NULL, NULL), np = parse_refs(p, 1, NULL, NULL, NULL), na = parse_refs(a, 1, NULL, NULL, NULL);
    int nb = parse_binds(b, 1, NULL, NULL, NULL), nr = parse_reps(r, 1, NULL, NULL, NULL);
    size_t size = sizeof(zb_desc_t) + (size_t)(ne + np + na) * sizeof(zb_lib_ref_t) + (size_t)nb * sizeof(zb_lib_bind_t)
                + (size_t)nr * sizeof(zb_lib_rep_t);
    zb_desc_t *d = zb_fmt_alloc(size);
    if (!d) { cJSON_Delete(root); if (err_) *err_ = ZB_FMT_E_NOMEM; return NULL; }
    memset(d, 0, size);
    d->refs = 1;
    copy_str(d->manuf, sizeof(d->manuf), em);
    copy_str(d->model, sizeof(d->model), en);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "v"), *tx = cJSON_GetObjectItemCaseSensitive(root, "d");
    const cJSON *mu = cJSON_GetObjectItemCaseSensitive(root, "multi");
    copy_str(d->vendor, sizeof(d->vendor), cJSON_IsString(v) ? v->valuestring : "");
    copy_str(d->text, sizeof(d->text), cJSON_IsString(tx) ? tx->valuestring : "");
    d->multi = cJSON_IsNumber(mu) && mu->valueint != 0;
    d->hash = zb_lib_hash(em, en);
    char *ptr = (char *)(d + 1);
    d->exp = (zb_lib_ref_t *)ptr; ptr += (size_t)ne * sizeof(zb_lib_ref_t);
    d->prop = (zb_lib_ref_t *)ptr; ptr += (size_t)np * sizeof(zb_lib_ref_t);
    d->act = (zb_lib_ref_t *)ptr; ptr += (size_t)na * sizeof(zb_lib_ref_t);
    d->bind = (zb_lib_bind_t *)ptr; ptr += (size_t)nb * sizeof(zb_lib_bind_t);
    d->rep = (zb_lib_rep_t *)ptr;
    bool t1 = false;
    uint16_t bad = 0;
    d->n_exp = (uint16_t)parse_refs(e, 1, d->exp, &bad, &t1);  d->trunc |= t1 ? 1 : 0;
    t1 = false; d->n_prop = (uint16_t)parse_refs(p, 1, d->prop, &bad, &t1); d->trunc |= t1 ? 2 : 0;
    t1 = false; d->n_act = (uint16_t)parse_refs(a, 1, d->act, &bad, &t1);  d->trunc |= t1 ? 4 : 0;
    t1 = false; d->n_bind = (uint16_t)parse_binds(b, 1, d->bind, &bad, &t1); d->trunc |= t1 ? 8 : 0;
    t1 = false; d->n_rep = (uint16_t)parse_reps(r, 1, d->rep, &bad, &t1);  d->trunc |= t1 ? 16 : 0;
    d->bad = bad;
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(root, "o");
    if (cJSON_IsObject(o)) d->options = cJSON_DetachItemFromObjectCaseSensitive(root, "o");
    cJSON_Delete(root);
    if (err_) *err_ = ZB_FMT_OK;
    return d;
}

void zb_fmt_desc_free(zb_desc_t *d)
{
    if (!d) return;
    if (d->refs > 1) { d->refs--; return; }
    if (d->options) cJSON_Delete(d->options);
    zb_fmt_free(d);
}

const zb_lib_ref_t *zb_fmt_ref_find(const zb_lib_ref_t *list, uint16_t n, uint8_t ep, const char *name)
{
    if (!list || !name) return NULL;
    for (uint16_t i = 0; i < n; i++)
        if (list[i].ep == ep && strcmp(list[i].name, name) == 0) return &list[i];
    return NULL;
}

bool zb_fmt_multi_ep(const zb_desc_t *d)
{
    if (!d) return false;
    if (d->multi) return true;
    uint8_t first = 0;
    for (uint16_t i = 0; i < d->n_exp + d->n_prop + d->n_act; i++)
    {
        const zb_lib_ref_t *x = i < d->n_exp ? &d->exp[i] : (i < d->n_exp + d->n_prop ? &d->prop[i - d->n_exp] : &d->act[i - d->n_exp - d->n_prop]);
        if (!first) first = x->ep;
        else if (x->ep != first) return true;
    }
    return false;
}

char *zb_fmt_key(char *out, size_t outlen, const char *name, uint8_t ep, bool multi)
{
    if (!out || !outlen) return out;
    if (multi) snprintf(out, outlen, "%s_%u", name ? name : "", (unsigned)ep);
    else snprintf(out, outlen, "%s", name ? name : "");
    return out;
}

int zb_fmt_unknown(const zb_desc_t *d, int kind, zb_lib_known_fn known, void *ctx, char *out, size_t outlen)
{
    if (out && outlen) out[0] = 0;
    if (!d || !known || kind < 0 || kind > 2) return 0;
    const zb_lib_ref_t *list = kind == 0 ? d->exp : (kind == 1 ? d->prop : d->act);
    uint16_t n = kind == 0 ? d->n_exp : (kind == 1 ? d->n_prop : d->n_act);
    int count = 0, used = 0;
    for (uint16_t i = 0; i < n; i++)
    {
        bool dup = false;
        for (uint16_t j = 0; j < i && !dup; j++) dup = strcmp(list[j].name, list[i].name) == 0;
        if (dup || known(ctx, kind, list[i].name)) continue;
        int w = -1;
        if (out && outlen && used + 1 < (int)outlen)
        {
            w = snprintf(out + used, outlen - (size_t)used, "%s%s", used ? "," : "", list[i].name);
            if (w > 0) used += w;
        }
        if (w >= 0 || !out || !outlen) count++;
    }
    return count;
}

uint32_t zb_fmt_backoff_s(uint32_t fails)
{
    return fails <= 1 ? 60u : (fails == 2 ? 300u : 1800u);
}
