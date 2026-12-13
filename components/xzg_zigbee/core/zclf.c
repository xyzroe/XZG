#include "zb_zclf.h"
#include <string.h>

bool zcl_parse_hdr(const uint8_t *p, size_t n, zcl_hdr_t *h)
{
    if (n < 3)
        return false;
    h->fc = p[0];
    size_t o = 1;
    h->manuf = 0;
    if (h->fc & ZCL_FC_MANUF) {
        if (n < 5)
            return false;
        h->manuf = (uint16_t)(p[1] | (p[2] << 8));
        o = 3;
    }
    h->tsn = p[o];
    h->cmd = p[o + 1];
    h->hdr_len = (uint8_t)(o + 2);
    return true;
}

size_t zcl_put_hdr(uint8_t *out, uint8_t fc, uint16_t manuf, uint8_t tsn, uint8_t cmd)
{
    size_t o = 0;
    if (manuf)
        fc |= ZCL_FC_MANUF;
    out[o++] = fc;
    if (fc & ZCL_FC_MANUF) {
        out[o++] = manuf & 0xFF;
        out[o++] = manuf >> 8;
    }
    out[o++] = tsn;
    out[o++] = cmd;
    return o;
}

int zclf_value_size(uint8_t type, const uint8_t *p, size_t n)
{
    int s = -1;
    if (type == 0x00)
        s = 0; // no data
    else if (type >= 0x08 && type <= 0x0F)
        s = type - 0x07;
    else if (type == 0x10)
        s = 1;
    else if (type >= 0x18 && type <= 0x1F)
        s = type - 0x17;
    else if (type >= 0x20 && type <= 0x27)
        s = type - 0x1F;
    else if (type >= 0x28 && type <= 0x2F)
        s = type - 0x27;
    else if (type == 0x30)
        s = 1;
    else if (type == 0x31 || type == 0x38 || type == 0xE8 || type == 0xE9)
        s = 2;
    else if (type == 0x39 || (type >= 0xE0 && type <= 0xE2) || type == 0xEA)
        s = 4;
    else if (type == 0x3A || type == 0xF0)
        s = 8;
    else if (type == 0xF1)
        s = 16;
    else if (type == 0x41 || type == 0x42) {
        if (n < 1)
            return -1;
        s = 1 + (p[0] == 0xFF ? 0 : p[0]);
    } else if (type == 0x43 || type == 0x44) {
        if (n < 2)
            return -1;
        uint16_t l = (uint16_t)(p[0] | (p[1] << 8));
        s = 2 + (l == 0xFFFF ? 0 : l);
    } else if (type == 0x48 || type == 0x50 || type == 0x51) { // array/set/bag: elemType, count16, elems
        if (n < 3)
            return -1;
        uint8_t et = p[0];
        uint16_t cnt = (uint16_t)(p[1] | (p[2] << 8));
        size_t o = 3;
        if (cnt == 0xFFFF)
            cnt = 0;
        for (uint16_t i = 0; i < cnt; i++) {
            int es = zclf_value_size(et, p + o, n - o);
            if (es < 0)
                return -1;
            o += es;
        }
        s = (int)o;
    } else if (type == 0x4C) { // struct: count16, (type, value)*
        if (n < 2)
            return -1;
        uint16_t cnt = (uint16_t)(p[0] | (p[1] << 8));
        size_t o = 2;
        if (cnt == 0xFFFF)
            cnt = 0;
        for (uint16_t i = 0; i < cnt; i++) {
            if (o >= n)
                return -1;
            uint8_t et = p[o++];
            int es = zclf_value_size(et, p + o, n - o);
            if (es < 0)
                return -1;
            o += es;
        }
        s = (int)o;
    }
    if (s < 0 || (size_t)s > n)
        return -1;
    return s;
}

int zcl_parse_attrs(uint8_t kind, const uint8_t *p, size_t n, zcl_attr_cb cb, void *arg)
{
    size_t o = 0;
    int cnt = 0;
    while (o < n) {
        zcl_attr_t a = {0};
        if (n - o < 2)
            return -1;
        a.id = (uint16_t)(p[o] | (p[o + 1] << 8));
        o += 2;
        if (kind == ZCL_CMD_READ_ATTR_RSP) {
            if (o >= n)
                return -1;
            a.status = p[o++];
            if (a.status != 0) {
                if (cb)
                    cb(&a, arg);
                cnt++;
                continue;
            }
        }
        if (o >= n)
            return -1;
        a.type = p[o++];
        int s = zclf_value_size(a.type, p + o, n - o);
        if (s < 0)
            return -1;
        a.val = p + o;
        a.len = (uint16_t)s;
        o += s;
        if (cb)
            cb(&a, arg);
        cnt++;
    }
    return cnt;
}

size_t zclf_build_read(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, const uint16_t *ids, uint8_t n_ids)
{
    if (sz < 5 + 2u * n_ids)
        return 0;
    size_t o = zcl_put_hdr(out, 0x00, manuf, tsn, ZCL_CMD_READ_ATTR);
    for (uint8_t i = 0; i < n_ids; i++) {
        out[o++] = ids[i] & 0xFF;
        out[o++] = ids[i] >> 8;
    }
    return o;
}

size_t zclf_build_write(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, uint16_t id, uint8_t type, const uint8_t *val, uint16_t len)
{
    if (sz < 8u + len)
        return 0;
    size_t o = zcl_put_hdr(out, 0x00, manuf, tsn, ZCL_CMD_WRITE_ATTR);
    out[o++] = id & 0xFF;
    out[o++] = id >> 8;
    out[o++] = type;
    memcpy(out + o, val, len);
    return o + len;
}

size_t zcl_build_config_report(uint8_t *out, size_t sz, uint8_t tsn, uint16_t manuf, uint16_t id, uint8_t type, uint16_t min_s, uint16_t max_s, uint64_t change)
{
    if (sz < 5 + 8 + 8)
        return 0;
    size_t o = zcl_put_hdr(out, 0x00, manuf, tsn, ZCL_CMD_CONFIG_REPORT);
    out[o++] = 0x00; // direction: reported
    out[o++] = id & 0xFF;
    out[o++] = id >> 8;
    out[o++] = type;
    out[o++] = min_s & 0xFF;
    out[o++] = min_s >> 8;
    out[o++] = max_s & 0xFF;
    out[o++] = max_s >> 8;
    if (zcl_is_analog(type)) {
        int s = zclf_value_size(type, NULL, 8);
        for (int i = 0; i < s; i++)
            out[o++] = (uint8_t)(change >> (8 * i));
    }
    return o;
}

size_t zcl_build_default_rsp(uint8_t *out, size_t sz, uint8_t fc_in, uint16_t manuf, uint8_t tsn, uint8_t cmd, uint8_t status)
{
    if (sz < 7)
        return 0;
    uint8_t fc = ((fc_in & ZCL_FC_DIR_SRV2CLI) ? 0 : ZCL_FC_DIR_SRV2CLI) | ZCL_FC_DISABLE_DEFRSP;
    size_t o = zcl_put_hdr(out, fc, (fc_in & ZCL_FC_MANUF) ? manuf : 0, tsn, ZCL_CMD_DEFAULT_RSP);
    out[o++] = cmd;
    out[o++] = status;
    return o;
}

size_t zcl_build_group(uint8_t *out, size_t sz, uint8_t tsn, uint8_t cmd, uint16_t group)
{
    if (sz < 8)
        return 0;
    size_t o = zcl_put_hdr(out, ZCL_FC_CLUSTER, 0, tsn, cmd);
    if (cmd == ZCL_GROUP_REMOVE_ALL)
        return o;
    if (cmd == ZCL_GROUP_GET_MEMBERSHIP) { // GroupCount + GroupList
        out[o++] = 1;
        out[o++] = (uint8_t)group;
        out[o++] = (uint8_t)(group >> 8);
    } else {
        out[o++] = (uint8_t)group;
        out[o++] = (uint8_t)(group >> 8);
        if (cmd == ZCL_GROUP_ADD)
            out[o++] = 0; // group name: empty (homed)
    }
    return o;
}

bool zcl_parse_group_rsp(const uint8_t *p, size_t n, zcl_hdr_t *h, zcl_group_rsp_t *r)
{
    if (!zcl_parse_hdr(p, n, h) || !(h->fc & ZCL_FC_CLUSTER))
        return false;
    const uint8_t *q = p + h->hdr_len;
    size_t m = n - h->hdr_len;
    memset(r, 0, sizeof(*r));
    r->cmd = h->cmd;
    if ((h->cmd == ZCL_GROUP_ADD || h->cmd == ZCL_GROUP_REMOVE) && m >= 3) {
        r->status = q[0];
        r->group = (uint16_t)(q[1] | (q[2] << 8));
    } else if (h->cmd == ZCL_GROUP_VIEW && m >= 4 && m >= (size_t)4 + q[3]) {
        r->status = q[0];
        r->group = (uint16_t)(q[1] | (q[2] << 8));
        r->name_len = q[3];
        r->name = q + 4;
    } else if (h->cmd == ZCL_GROUP_GET_MEMBERSHIP && m >= 2 && m >= (size_t)2 + 2u * q[1]) {
        r->capacity = q[0];
        r->n_list = q[1];
        r->list = q + 2;
    } else
        return false;
    return true;
}

bool zcl_is_analog(uint8_t type)
{
    return (type >= 0x20 && type <= 0x2F) || (type >= 0x38 && type <= 0x3A) || (type >= 0xE0 && type <= 0xE2);
}

bool zcl_attr_int(const zcl_attr_t *a, int64_t *out)
{
    uint8_t t = a->type;
    if (a->status || !a->val)
        return false;
    bool sign = (t >= 0x28 && t <= 0x2F);
    bool ok = (t >= 0x08 && t <= 0x31) && t != 0x41;
    if (!ok || a->len == 0 || a->len > 8)
        return false;
    uint64_t v = 0;
    for (int i = a->len - 1; i >= 0; i--)
        v = (v << 8) | a->val[i];
    if (sign && a->len < 8 && (v & (1ULL << (8 * a->len - 1))))
        v |= ~0ULL << (8 * a->len);
    *out = (int64_t)v;
    return true;
}

static double half_to_double(uint16_t h)
{
    int e = (h >> 10) & 0x1F, m = h & 0x3FF;
    double v;
    if (e == 0)
        v = m / 1024.0 / 16384.0;
    else if (e == 31)
        v = m ? 0.0 / 0.0 : 1.0 / 0.0;
    else {
        v = 1.0 + m / 1024.0;
        for (int i = 15; i < e; i++)
            v *= 2;
        for (int i = e; i < 15; i++)
            v /= 2;
    }
    return (h & 0x8000) ? -v : v;
}

bool zcl_attr_float(const zcl_attr_t *a, double *out)
{
    if (a->status || !a->val)
        return false;
    if (a->type == 0x39 && a->len == 4) {
        float f;
        uint32_t u = (uint32_t)a->val[0] | ((uint32_t)a->val[1] << 8) | ((uint32_t)a->val[2] << 16) | ((uint32_t)a->val[3] << 24);
        memcpy(&f, &u, 4);
        *out = f;
        return true;
    }
    if (a->type == 0x3A && a->len == 8) {
        double d;
        uint64_t u = 0;
        for (int i = 7; i >= 0; i--)
            u = (u << 8) | a->val[i];
        memcpy(&d, &u, 8);
        *out = d;
        return true;
    }
    if (a->type == 0x38 && a->len == 2) {
        *out = half_to_double((uint16_t)(a->val[0] | (a->val[1] << 8)));
        return true;
    }
    int64_t i;
    if (!zcl_attr_int(a, &i))
        return false;
    *out = (double)i;
    return true;
}

size_t zcl_attr_str(const zcl_attr_t *a, char *out, size_t sz)
{
    if (!sz)
        return 0;
    out[0] = 0;
    if (a->status || !a->val || (a->type != 0x41 && a->type != 0x42 && a->type != 0x43 && a->type != 0x44))
        return 0;
    size_t hl = (a->type >= 0x43) ? 2 : 1;
    size_t l = a->len > hl ? a->len - hl : 0;
    const uint8_t *s = a->val + hl;
    size_t o = 0;
    for (size_t i = 0; i < l && o + 1 < sz; i++) {
        if (!s[i])
            break;
        out[o++] = (s[i] >= 0x20 && s[i] < 0x7F) ? (char)s[i] : '.';
    }
    while (o && out[o - 1] == ' ')
        o--;
    out[o] = 0;
    return o;
}
