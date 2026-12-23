#include "loader_manifest.h"
#include <string.h>
#include "cJSON.h"
#include "manifest.h"

static int token(const cJSON *o, const char *k, char *out, size_t n)   /* file name or tag: no path tricks */
{
    const cJSON *i = cJSON_GetObjectItem(o, k);
    if (!cJSON_IsString(i) || !i->valuestring[0] || strlen(i->valuestring) >= n || strstr(i->valuestring, "..")) return 0;
    for (const char *s = i->valuestring; *s; s++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || strchr(".-_", *s))) return 0;
    strcpy(out, i->valuestring);
    return 1;
}

static int file(const cJSON *v, const char *k, struct ldr_file *f)
{
    const cJSON *o = cJSON_GetObjectItem(v, k), *sz = cJSON_GetObjectItem(o, "size"), *sha = cJSON_GetObjectItem(o, "sha256");
    if (!token(o, "file", f->file, sizeof f->file) || !cJSON_IsNumber(sz) || sz->valuedouble < 4096 || sz->valuedouble > 16777216) return 0;
    f->size = (uint32_t)sz->valuedouble;
    return cJSON_IsString(sha) && br_hex32(sha->valuestring, f->sha);
}

const char *ldr_manifest_parse(const char *body, const char *variant, struct ldr_release *r)
{
    memset(r, 0, sizeof *r);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    if (!j) return "manifest: not JSON";
    const char *e = NULL;
    const cJSON *s = cJSON_GetObjectItem(j, "schema"), *v = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItem(j, "variants"), variant);
    if (!cJSON_IsNumber(s) || s->valueint != 2) e = "manifest: unknown schema";
    else if (!token(j, "tag", r->tag, sizeof r->tag)) e = "manifest: bad tag";
    else if (!cJSON_IsObject(v)) e = "manifest: variant missing";
    else if (!file(v, "app", &r->app)) e = "manifest: bad app entry";
    else if (!file(v, "fs", &r->fs)) e = "manifest: bad fs entry";
    cJSON_Delete(j);
    return e;
}
