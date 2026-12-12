// LUMI (Aqara/Xiaomi) properties, basic set (homed properties/lumi.cpp), line D
#include "zb_power.h"
#include <math.h>
#include <string.h>
#include "handlers_priv.h"

static bool is_battery(const zb_device_t *d) { return zb_ps_battery((uint8_t)zbh_opt_num(d, "powerSource", d->power_source)); } // homed batteryPowered()

static int percentage(double min, double max, double v)
{
    if (v <= min) return 0;
    if (v >= max) return 100;
    return (int)round((v - min) / (max - min) * 100);
}

static void lumi_dp(zb_device_t *d, uint16_t dp, uint8_t type, const uint8_t *v, uint16_t n, cJSON *st)
{
    double x = 0;
    bool num = zcl_value_num(type, v, n, &x);
    switch (dp)
    {
    case 0x0001:
        if (num && is_battery(d)) zbh_set_num(st, "battery", percentage(2850, 3000, x));
        break;
    case 0x0003:
        if (num && strcmp(d->model, "lumi.sen_ill.mgl01") && strncmp(d->model, "lumi.remote.b", 13)) zbh_set_num(st, "temperature", (int8_t)v[0]);
        break;
    case 0x0005:
        if (num) zbh_set_num(st, "outageCount", x - 1);
        break;
    case 0x0095:
        if (num) zbh_set_num(st, "energy", round(x * 100) / 100);
        break;
    case 0x0096:
        if (num) zbh_set_num(st, "voltage", round(x) / 10);
        break;
    case 0x0097:
        if (num) zbh_set_num(st, "current", round(x) / 1000);
        break;
    case 0x0098:
        if (num) zbh_set_num(st, "power", round(x * 100) / 100);
        break;
    case 0x00A0:
    case 0x013A:
        if (num) zbh_set_bool(st, !strcmp(d->model, "lumi.sensor_gas.acn02") ? "gas" : "smoke", x != 0);
        break;
    case 0x0201:
    case 0xFF19:
        if (num) zbh_set_bool(st, "statusMemory", x != 0);
        break;
    default:
        break;
    }
}

// TLV inside attr 0xFF01 (basic, char string) / 0x00F7 (0xFCC0, octet string): tag(1) type(1) value
static void lumi_tlv(zb_device_t *d, const uint8_t *p, uint16_t n, cJSON *st)
{
    uint16_t i = 0;
    while (i + 2 <= n)
    {
        uint8_t tag = p[i], type = p[i + 1];
        uint16_t sz = zcl_value_size(type, p + i + 2, (uint16_t)(n - i - 2));
        if (!sz) break;
        lumi_dp(d, tag, type, p + i + 2, sz, st);
        i = (uint16_t)(i + 2 + sz);
    }
}

typedef struct { zb_device_t *d; uint16_t cluster; cJSON *st; } lumi_ctx_t;
static void lumi_attr(const zcl_attr_t *a, void *arg)
{
    lumi_ctx_t *c = arg;
    if ((a->id == 0xFF01 || a->id == 0x00F7) && (a->type == 0x41 || a->type == 0x42) && a->vlen >= 1)
        lumi_tlv(c->d, a->val + 1, (uint16_t)(a->vlen - 1), c->st);
    else if (c->cluster == ZCL_LUMI || a->id == 0xFF19)
        lumi_dp(c->d, a->id, a->type, a->val, a->vlen, c->st);
}
static void p_lumi_data(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep;
    if (cluster != ZCL_BASIC && cluster != ZCL_LUMI) return;
    zcl_frame_t f;
    if (!zcl_parse(zcl, len, &f)) return;
    lumi_ctx_t c = { d, cluster, st };
    zcl_foreach_attr(&f, lumi_attr, &c);
}

// Old LUMI buttons: on/off attr 0x0000 (0 = press, 1 = release) and 0x8000 (click count)
static void cb_btn(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st)
{
    (void)d; (void)a;
    if (isnan(v)) return;
    int i = (int)v;
    if (attr == 0x8000)
    {
        const char *s = i == 1 ? "singleClick" : i == 2 ? "doubleClick" : i == 3 ? "tripleClick" : i == 4 ? "quadrupleClick" : "multipleClick";
        zbh_set_str(st, "action", s);
    }
    else if (attr == 0x0000 && i == 1)
        zbh_set_str(st, "action", "release");
}
static void p_lumi_button(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zbh_attrs(d, zcl, len, 0xFFFF, cb_btn, st);
}

// Multistate input present value 0x0055
static void cb_sw(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st)
{
    (void)d; (void)a;
    if (isnan(v) || attr != 0x0055) return;
    const char *s = NULL;
    switch ((int)v)
    {
    case 0x00: case 0x10: s = "hold"; break;
    case 0x01: s = "singleClick"; break;
    case 0x02: s = "doubleClick"; break;
    case 0x03: s = "tripleClick"; break;
    case 0x11: case 0xFF: s = "release"; break;
    case 0x12: s = "shake"; break;
    default: break;
    }
    if (s) zbh_set_str(st, "action", s);
}
static void p_lumi_switch(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len, cJSON *st)
{
    (void)ep; (void)cluster;
    zbh_attrs(d, zcl, len, 0x0055, cb_sw, st);
}

const zb_prop_entry_t zb_props_lumi[] = {
    { "lumiData", p_lumi_data, 0xFFFF }, // basic 0xFF01 + 0xFCC0
    { "lumiButtonAction", p_lumi_button, ZCL_ON_OFF },
    { "lumiSwitchAction", p_lumi_switch, ZCL_MULTISTATE_INPUT },
    { NULL, NULL, 0 },
};
