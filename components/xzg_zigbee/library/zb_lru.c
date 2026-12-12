// IDF-free part of the library client: LRU table and negative cache (§3.3). Host-tested in tests/zigbee.
#include <stdio.h>
#include <string.h>
#include "zb_lib.h"

void zb_lru_init(zb_lru_t *l, zb_lru_ent_t *storage, uint16_t cap)
{
    l->e = storage;
    l->cap = storage ? cap : 0;
    l->n = 0;
}

int zb_lru_find(const zb_lru_t *l, uint32_t hash)
{
    for (uint16_t i = 0; i < l->n; i++)
        if (l->e[i].hash == hash) return i;
    return -1;
}

int zb_lru_upsert(zb_lru_t *l, uint32_t hash, uint32_t size, uint32_t now)
{
    int i = zb_lru_find(l, hash);
    if (i < 0)
    {
        if (l->n >= l->cap) return -1;
        i = l->n++;
        l->e[i].hash = hash;
        l->e[i].checked = now;
    }
    l->e[i].size = size;
    l->e[i].atime = now;
    return i;
}

void zb_lru_remove(zb_lru_t *l, int idx)
{
    if (idx < 0 || (uint16_t)idx >= l->n) return;
    l->e[idx] = l->e[l->n - 1];
    l->n--;
}

void zb_lru_touch(zb_lru_t *l, int idx, uint32_t now)
{
    if (idx >= 0 && (uint16_t)idx < l->n) l->e[idx].atime = now;
}

uint32_t zb_lru_bytes(const zb_lru_t *l)
{
    uint32_t sum = 0;
    for (uint16_t i = 0; i < l->n; i++) sum += l->e[i].size;
    return sum;
}

int zb_lru_victim(const zb_lru_t *l, const uint32_t *pinned, size_t n_pinned)
{
    int best = -1;
    for (uint16_t i = 0; i < l->n; i++)
    {
        bool pin = false;
        for (size_t k = 0; k < n_pinned && !pin; k++) pin = pinned[k] == l->e[i].hash;
        if (pin) continue;
        if (best < 0 || l->e[i].atime < l->e[best].atime) best = i;
    }
    return best;
}

void zb_neg_init(zb_neg_t *n, zb_neg_ent_t *storage, uint8_t cap)
{
    n->e = storage;
    n->cap = storage ? cap : 0;
    n->n = 0;
}

void zb_neg_add(zb_neg_t *n, uint32_t hash, uint32_t now)
{
    for (uint8_t i = 0; i < n->n; i++)
        if (n->e[i].hash == hash) { n->e[i].until = now + ZB_LIB_NEG_TTL_S; return; }
    uint8_t slot;
    if (n->n < n->cap) slot = n->n++;
    else
    {
        slot = 0;
        for (uint8_t i = 1; i < n->n; i++)                          // replace the entry that expires first
            if (n->e[i].until < n->e[slot].until) slot = i;
    }
    n->e[slot].hash = hash;
    n->e[slot].until = now + ZB_LIB_NEG_TTL_S;
}

bool zb_neg_has(const zb_neg_t *n, uint32_t hash, uint32_t now)
{
    for (uint8_t i = 0; i < n->n; i++)
        if (n->e[i].hash == hash && (int32_t)(n->e[i].until - now) > 0) return true;
    return false;
}

void zb_neg_clear(zb_neg_t *n)
{
    n->n = 0;
}

char *zb_neg_dump(const zb_neg_t *n, char *out, size_t outlen)
{
    size_t used = 0;
    if (!out || outlen < 16) return out;
    used = (size_t)snprintf(out, outlen, "{\"schema\":1,\"n\":[");
    for (uint8_t i = 0; i < n->n && used + 32 < outlen; i++)
    {
        char hs[9];
        zb_lib_hash_str(n->e[i].hash, hs);
        used += (size_t)snprintf(out + used, outlen - used, "%s[\"%s\",%lu]", i ? "," : "", hs, (unsigned long)n->e[i].until);
    }
    if (used + 2 > outlen) used = outlen - 2;
    out[used++] = ']';
    out[used++] = '}';
    out[used] = 0;
    return out;
}

int zb_neg_load(zb_neg_t *n, const char *json, size_t len, uint32_t now)
{
    if (!json || !len) return 0;
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return -1;
    int count = 0;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, "n");
    for (const cJSON *it = cJSON_IsArray(a) ? a->child : NULL; it && n->n < n->cap; it = it->next)
    {
        const cJSON *h = it->child, *u = h ? h->next : NULL;
        uint32_t hash;
        if (cJSON_IsArray(it) && cJSON_IsString(h) && cJSON_IsNumber(u) && zb_fmt_hash_parse(h->valuestring, &hash) == ZB_FMT_OK
            && (int32_t)(u->valuedouble - now) > 0)
        {
            n->e[n->n].hash = hash;
            n->e[n->n].until = (uint32_t)u->valuedouble;
            n->n++;
            count++;
        }
    }
    cJSON_Delete(root);
    return count;
}
