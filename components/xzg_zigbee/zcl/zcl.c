// ZCL helpers (line D), see zb_zcl.h
#include "zb_zcl.h"
#include <string.h>

bool zcl_parse(const uint8_t *buf, uint16_t len, zcl_frame_t *out)
{
    if (!buf || len < 3) return false;
    memset(out, 0, sizeof(*out));
    uint16_t o = 0;
    out->fc = buf[o++];
    if (out->fc & ZCL_FC_MANUF)
    {
        if (len < 5) return false;
        out->manuf = zcl_le16(buf + o);
        o += 2;
    }
    out->tsn = buf[o++];
    out->cmd = buf[o++];
    out->payload = buf + o;
    out->plen = (uint16_t)(len - o);
    return true;
}

// Fixed size of analog/discrete types, 0 = variable or unknown
static uint16_t fixed_size(uint8_t t)
{
    if (t >= 0x08 && t <= 0x0F) return (uint16_t)(t - 0x07);  // data8..data64
    if (t == 0x10) return 1;                                   // bool
    if (t >= 0x18 && t <= 0x1F) return (uint16_t)(t - 0x17);  // bitmap8..64
    if (t >= 0x20 && t <= 0x27) return (uint16_t)(t - 0x1F);  // uint8..64
    if (t >= 0x28 && t <= 0x2F) return (uint16_t)(t - 0x27);  // int8..64
    if (t == 0x30) return 1;                                   // enum8
    if (t == 0x31) return 2;                                   // enum16
    if (t == 0x38) return 2;                                   // semi float
    if (t == 0x39) return 4;                                   // float
    if (t == 0x3A) return 8;                                   // double
    if (t == 0xE0) return 4;                                   // time of day
    if (t == 0xE1) return 4;                                   // date
    if (t == 0xE2) return 4;                                   // UTC
    if (t == 0xE8) return 2;                                   // cluster id
    if (t == 0xE9) return 2;                                   // attr id
    if (t == 0xEA) return 4;                                   // bacnet oid
    if (t == 0xF0) return 8;                                   // IEEE
    if (t == 0xF1) return 16;                                  // 128-bit key
    return 0;
}

uint16_t zcl_value_size(uint8_t type, const uint8_t *p, uint16_t avail)
{
    uint16_t n = fixed_size(type);
    if (!n)
    {
        if (type == 0x41 || type == 0x42) { if (avail < 1) return 0; n = (uint16_t)(1 + (p[0] == 0xFF ? 0 : p[0])); }
        else if (type == 0x43 || type == 0x44) { if (avail < 2) return 0; uint16_t l = zcl_le16(p); n = (uint16_t)(2 + (l == 0xFFFF ? 0 : l)); }
        else if (type == 0x48 || type == 0x4C || type == 0x50 || type == 0x51) return 0; // arrays/struct/set: unsupported
        else return 0;
    }
    return n <= avail ? n : 0;
}

bool zcl_value_num(uint8_t type, const uint8_t *p, uint16_t avail, double *out)
{
    uint16_t n = fixed_size(type);
    if (!n || n > avail) return false;
    if (type == 0x39)
    {
        float f;
        uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        memcpy(&f, &u, 4);
        *out = f;
        return true;
    }
    if (type == 0x3A || type == 0x38 || type >= 0xE0) return false;
    if (n > 8) return false;
    uint64_t u = 0;
    for (int i = n - 1; i >= 0; i--) u = (u << 8) | p[i];
    if (type >= 0x28 && type <= 0x2F)
    {
        int sh = 64 - 8 * n;
        *out = (double)((int64_t)(u << sh) >> sh);
    }
    else
        *out = (double)u;
    return true;
}

bool zcl_value_str(uint8_t type, const uint8_t *p, uint16_t avail, char *buf, size_t bufsz)
{
    if ((type != 0x41 && type != 0x42) || avail < 1 || bufsz == 0) return false;
    size_t l = p[0] == 0xFF ? 0 : p[0];
    if (l > (size_t)(avail - 1)) return false;
    if (l >= bufsz) l = bufsz - 1;
    memcpy(buf, p + 1, l);
    buf[l] = 0;
    return true;
}

int zcl_foreach_attr(const zcl_frame_t *f, zcl_attr_cb cb, void *arg)
{
    if (zcl_is_cluster_cmd(f) || (f->cmd != ZCL_CMD_REPORT && f->cmd != ZCL_CMD_READ_RSP)) return 0;
    const uint8_t *p = f->payload;
    uint16_t left = f->plen;
    int count = 0;
    while (left >= 3)
    {
        zcl_attr_t a = { .id = zcl_le16(p) };
        p += 2; left -= 2;
        if (f->cmd == ZCL_CMD_READ_RSP)
        {
            uint8_t st = *p++; left--;
            if (st != 0) continue; // unsupported attribute: no type/value follows
            if (left < 1) break;
        }
        a.type = *p++; left--;
        uint16_t n = zcl_value_size(a.type, p, left);
        if (!n) break;
        a.val = p; a.vlen = n;
        cb(&a, arg);
        count++;
        p += n; left -= n;
    }
    return count;
}

uint16_t zcl_build_cmd(uint8_t *buf, uint16_t cap, bool cluster_specific, uint16_t manuf, uint8_t tsn, uint8_t cmd,
                       const uint8_t *payload, uint16_t plen)
{
    uint16_t need = (uint16_t)(3 + (manuf ? 2 : 0) + plen), o = 0;
    if (need > cap) return 0;
    buf[o++] = (uint8_t)((cluster_specific ? ZCL_FC_CLUSTER : 0) | (manuf ? ZCL_FC_MANUF : 0));
    if (manuf) { buf[o++] = (uint8_t)manuf; buf[o++] = (uint8_t)(manuf >> 8); }
    buf[o++] = tsn;
    buf[o++] = cmd;
    if (plen) memcpy(buf + o, payload, plen);
    return need;
}

uint16_t zcl_build_write(uint8_t *buf, uint16_t cap, uint16_t manuf, uint8_t tsn, uint16_t attr, uint8_t type,
                         const uint8_t *val, uint16_t vlen)
{
    uint8_t pl[64];
    if (vlen + 3 > sizeof(pl)) return 0;
    pl[0] = (uint8_t)attr; pl[1] = (uint8_t)(attr >> 8); pl[2] = type;
    memcpy(pl + 3, val, vlen);
    return zcl_build_cmd(buf, cap, false, manuf, tsn, ZCL_CMD_WRITE, pl, (uint16_t)(vlen + 3));
}

uint16_t zcl_build_read(uint8_t *buf, uint16_t cap, uint16_t manuf, uint8_t tsn, const uint16_t *attrs, int n)
{
    uint8_t pl[32];
    if (n < 0 || n * 2 > (int)sizeof(pl)) return 0;
    for (int i = 0; i < n; i++) { pl[2 * i] = (uint8_t)attrs[i]; pl[2 * i + 1] = (uint8_t)(attrs[i] >> 8); }
    return zcl_build_cmd(buf, cap, false, manuf, tsn, ZCL_CMD_READ, pl, (uint16_t)(n * 2));
}
