// Host tool: validate a dbgen.py output directory with the real parser.
// Usage: checkdb <dir with index.json and <hash>.json>   (tests/zigbee/run.sh runs it when ZBDB=<dir>/v1 is set)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zb_lib.h"

static char *slurp(const char *path, size_t *len)
{
    static char buf[ZB_LIB_MAX_DESC];
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    *len = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    return buf;
}

static int count_names(const cJSON *list)
{
    int n = 0;
    for (const cJSON *it = list ? list->child : NULL; it; it = it->next)
    {
        const cJSON *names = cJSON_GetObjectItemCaseSensitive(it, "n");
        if (!names) names = cJSON_GetObjectItemCaseSensitive(it, "x");
        if (cJSON_IsArray(names)) n += cJSON_GetArraySize(names);
        else if (cJSON_IsString(names)) n++;
    }
    return n;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: checkdb <dir>\n"); return 2; }
    char path[512];
    size_t len;
    snprintf(path, sizeof(path), "%s/index.json", argv[1]);
    char *idx = slurp(path, &len);
    int schema = 0, count = 0, bad = 0, truncated = 0;
    uint32_t *hashes = idx ? zb_fmt_index_load(idx, len, &schema, &count) : NULL;
    if (!hashes) { fprintf(stderr, "index.json unusable\n"); return 1; }
    size_t total = 0;
    unsigned long exp_max = 0;
    for (int i = 0; i < count; i++)
    {
        char hs[9];
        zb_lib_hash_str(hashes[i], hs);
        snprintf(path, sizeof(path), "%s/%s.json", argv[1], hs);
        char *json = slurp(path, &len);
        if (!json) { printf("MISSING %s\n", hs); bad++; continue; }
        total += len;
        cJSON *root = cJSON_ParseWithLength(json, len);
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(root, "m"), *n = cJSON_GetObjectItemCaseSensitive(root, "n");
        if (!cJSON_IsString(m) && !cJSON_IsString(n)) { printf("NO m/n %s\n", hs); bad++; cJSON_Delete(root); continue; }
        int err = 0;
        zb_desc_t *d = zb_fmt_desc_parse(json, len, cJSON_IsString(m) ? m->valuestring : "SomeManufacturer",
                                         cJSON_IsString(n) ? n->valuestring : "SomeModel", &err);
        if (!d) { printf("PARSE FAIL %s err=%d\n", hs, err); bad++; cJSON_Delete(root); continue; }
        int ne = count_names(cJSON_GetObjectItemCaseSensitive(root, "e")), np = count_names(cJSON_GetObjectItemCaseSensitive(root, "p"));
        int na = count_names(cJSON_GetObjectItemCaseSensitive(root, "a"));
        int ok = d->hash == hashes[i] && d->n_exp == (ne > 64 ? 64 : ne) && d->n_prop == (np > 64 ? 64 : np) && d->n_act == (na > 64 ? 64 : na)
                 && d->bad == 0 && (!cJSON_IsString(m) || strcmp(d->manuf, m->valuestring) == 0) && (!cJSON_IsString(n) || strcmp(d->model, n->valuestring) == 0);
        if (d->trunc) truncated++;
        if (d->n_exp > exp_max) exp_max = d->n_exp;
        if (!ok) { printf("MISMATCH %s exp %u/%d prop %u/%d act %u/%d bad %u trunc %u\n", hs, d->n_exp, ne, d->n_prop, np, d->n_act, na, d->bad, d->trunc); bad++; }
        zb_fmt_desc_free(d);
        cJSON_Delete(root);
    }
    free(hashes);
    printf("checkdb: schema %d, %d descriptions, %lu bytes, longest expose list %lu, %d truncated, %d bad -> %s\n",
           schema, count, (unsigned long)total, exp_max, truncated, bad, bad ? "FAILED" : "OK");
    return bad ? 1 : 0;
}
