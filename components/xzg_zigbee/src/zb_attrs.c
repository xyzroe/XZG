#include <string.h>
#include <stdio.h>
#include "zb_attrs.h"
#include "zb_zclf.h"

typedef struct { uint16_t c; uint8_t n; uint16_t a[12]; } known_t;
static const known_t KNOWN[] = {
    {0x0000, 8, {0x0000, 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0007, 0x4000}},
    {0x0001, 3, {0x0020, 0x0021, 0x0033}},
    {0x0002, 1, {0x0000}},
    {0x0006, 3, {0x0000, 0x4003, 0x8002}},
    {0x0008, 1, {0x0000}},
    {0x000C, 1, {0x0055}},
    {0x0012, 1, {0x0055}},
    {0x0102, 2, {0x0008, 0x0009}},
    {0x0201, 4, {0x0000, 0x0012, 0x001C, 0x0010}},
    {0x0300, 5, {0x0000, 0x0001, 0x0003, 0x0004, 0x0007}},
    {0x0400, 1, {0x0000}},
    {0x0402, 1, {0x0000}},
    {0x0403, 1, {0x0000}},
    {0x0405, 1, {0x0000}},
    {0x0406, 1, {0x0000}},
    {0x0408, 1, {0x0000}},
    {0x040D, 1, {0x0000}},
    {0x042A, 1, {0x0000}},
    {0x042E, 1, {0x0000}},
    {0x0500, 3, {0x0000, 0x0001, 0x0002}},
    {0x0702, 4, {0x0000, 0x0300, 0x0301, 0x0302}},
    {0x0B04, 9, {0x0505, 0x0508, 0x050B, 0x0600, 0x0601, 0x0602, 0x0603, 0x0604, 0x0605}},
};

int zb_attrs_known(uint16_t cluster, uint16_t *out, int max)
{
    for (size_t i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++)
        if (KNOWN[i].c == cluster) {
            int n = KNOWN[i].n < max ? KNOWN[i].n : max;
            memcpy(out, KNOWN[i].a, n * sizeof(uint16_t));
            return n;
        }
    return 0;
}

static int num(const cJSON *o, const char *k)
{
    const cJSON *x = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(x) ? x->valueint : -1;
}

static void set_num(cJSON *o, const char *k, double v)
{
    cJSON_DeleteItemFromObject(o, k);
    cJSON_AddNumberToObject(o, k, v);
}

static void set_str(cJSON *o, const char *k, const char *v)
{
    cJSON_DeleteItemFromObject(o, k);
    cJSON_AddStringToObject(o, k, v);
}

cJSON *zb_attrs_entry(cJSON *arr, uint8_t ep, uint16_t cluster, uint16_t attr)
{
    cJSON *it;
    cJSON_ArrayForEach(it, arr)
    if (num(it, "ep") == ep && num(it, "cluster") == cluster && num(it, "attr") == attr)
        return it;
    it = cJSON_CreateObject();
    cJSON_AddNumberToObject(it, "ep", ep);
    cJSON_AddNumberToObject(it, "cluster", cluster);
    cJSON_AddNumberToObject(it, "attr", attr);
    cJSON_AddStringToObject(it, "st", "notRead");
    cJSON_AddItemToArray(arr, it);
    return it;
}

void zb_attrs_pending(cJSON *arr, uint8_t ep, uint16_t cluster, uint16_t attr, uint32_t now_ms)
{
    cJSON *e = zb_attrs_entry(arr, ep, cluster, attr);
    set_str(e, "st", "pending");
    set_num(e, "sent", now_ms);
}

typedef struct { cJSON *arr; uint8_t ep; uint16_t c; double ts; } ctx_t;

static void on_attr(const zcl_attr_t *a, void *arg)
{
    ctx_t *x = arg;
    cJSON *e = zb_attrs_entry(x->arr, x->ep, x->c, a->id);
    cJSON_DeleteItemFromObject(e, "sent");
    cJSON_DeleteItemFromObject(e, "value");
    set_num(e, "ts", x->ts);
    if (a->status) {
        set_str(e, "st", a->status == 0x86 ? "unsupported" : "error");
        set_num(e, "status", a->status);
        return;
    }
    cJSON_DeleteItemFromObject(e, "status");
    set_str(e, "st", "ok");
    set_num(e, "type", a->type);
    int64_t iv;
    double dv;
    char s[64];
    if ((a->type == 0x41 || a->type == 0x42) && zcl_attr_str(a, s, sizeof(s)) < sizeof(s))
        cJSON_AddStringToObject(e, "value", s);
    else if (zcl_attr_int(a, &iv))
        cJSON_AddNumberToObject(e, "value", (double)iv);
    else if (zcl_attr_float(a, &dv))
        cJSON_AddNumberToObject(e, "value", dv);
    else {
        size_t o = 0;
        for (uint16_t i = 0; i < a->len && o + 3 < sizeof(s); i++)
            o += snprintf(s + o, sizeof(s) - o, "%02x", a->val[i]);
        s[o] = 0;
        cJSON_AddStringToObject(e, "value", s);
    }
}

int zb_attrs_apply(cJSON *arr, uint8_t ep, uint16_t cluster, uint8_t kind, const uint8_t *p, size_t n, double ts)
{
    ctx_t x = {arr, ep, cluster, ts};
    return zcl_parse_attrs(kind, p, n, on_attr, &x);
}

int zb_attrs_expire(cJSON *arr, uint32_t now_ms, uint32_t timeout_ms)
{
    int n = 0;
    cJSON *it;
    cJSON_ArrayForEach(it, arr)
    {
        const cJSON *st = cJSON_GetObjectItem(it, "st"), *sent = cJSON_GetObjectItem(it, "sent");
        if (cJSON_IsString(st) && !strcmp(st->valuestring, "pending") && cJSON_IsNumber(sent) &&
            (int32_t)(now_ms - (uint32_t)sent->valuedouble) >= (int32_t)timeout_ms) {
            set_str(it, "st", "timeout");
            n++;
        }
    }
    return n;
}
