// ZDP request builders and response parsers (pure C). Payloads exclude the ZDP TSN.
#include <string.h>
#include "zb_core_int.h"

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

uint16_t zdo_build_nwk(uint8_t *out, uint16_t nwk)
{
    out[0] = nwk & 0xFF;
    out[1] = nwk >> 8;
    return 2;
}

uint16_t zdo_build_simple(uint8_t *out, uint16_t nwk, uint8_t ep)
{
    zdo_build_nwk(out, nwk);
    out[2] = ep;
    return 3;
}

uint16_t zdo_build_bind(uint8_t *out, uint64_t src_ieee, uint8_t src_ep, uint16_t cluster, uint64_t dst_ieee, uint8_t dst_ep)
{
    uint8_t *p = out;
    for (int i = 0; i < 8; i++)
        *p++ = (uint8_t)(src_ieee >> (8 * i));
    *p++ = src_ep;
    *p++ = cluster & 0xFF;
    *p++ = cluster >> 8;
    *p++ = 0x03; // 64-bit dst
    for (int i = 0; i < 8; i++)
        *p++ = (uint8_t)(dst_ieee >> (8 * i));
    *p++ = dst_ep;
    return (uint16_t)(p - out);
}

bool zdo_parse_node_desc(const uint8_t *p, uint16_t n, zdo_node_desc_t *o)
{
    memset(o, 0, sizeof(*o));
    if (n < 3)
        return false;
    o->status = p[0];
    o->nwk = le16(p + 1);
    if (o->status)
        return true;
    if (n < 3 + 5)
        return false;
    o->logical_type = p[3] & 0x07;
    o->mac_cap = p[5];
    o->manuf = le16(p + 6);
    return true;
}

bool zdo_parse_active_ep(const uint8_t *p, uint16_t n, zdo_active_ep_t *o)
{
    memset(o, 0, sizeof(*o));
    if (n < 3)
        return false;
    o->status = p[0];
    o->nwk = le16(p + 1);
    if (o->status)
        return true;
    if (n < 4 || n < 4 + p[3])
        return false;
    o->n = p[3] > 32 ? 32 : p[3];
    memcpy(o->ep, p + 4, o->n);
    return true;
}

bool zdo_parse_simple(const uint8_t *p, uint16_t n, zdo_simple_t *o)
{
    memset(o, 0, sizeof(*o));
    if (n < 3)
        return false;
    o->status = p[0];
    o->nwk = le16(p + 1);
    if (o->status)
        return true;
    if (n < 4 + 7 || n < 4 + p[3])
        return false;
    const uint8_t *d = p + 4, *end = p + 4 + p[3];
    o->ep = d[0];
    o->profile = le16(d + 1);
    o->dev_id = le16(d + 3);
    d += 6; // ep, profile, devid, version
    uint8_t ni = *d++;
    if (d + 2 * ni + 1 > end)
        return false;
    for (int i = 0; i < ni; i++, d += 2)
        if (o->n_in < 32)
            o->in[o->n_in++] = le16(d);
    uint8_t no = *d++;
    if (d + 2 * no > end)
        return false;
    for (int i = 0; i < no; i++, d += 2)
        if (o->n_out < 32)
            o->out[o->n_out++] = le16(d);
    return true;
}
