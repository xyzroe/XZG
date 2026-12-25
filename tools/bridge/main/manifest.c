#include "manifest.h"
#include <string.h>
#include <stdio.h>
#include "cJSON.h"
#include "../../../main/xzg_cores.h"

int br_hex32(const char *h, uint8_t out[32])
{
    if (!h || strlen(h) != 64) return 0;
    for (int i = 0; i < 64; i++) {
        char c = h[i];
        int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (v < 0) return 0;
        if (i & 1) out[i / 2] |= (uint8_t)v; else out[i / 2] = (uint8_t)(v << 4);
    }
    return 1;
}

static int jstr(const cJSON *o, const char *k, char *out, size_t n)
{
    const cJSON *i = cJSON_GetObjectItem(o, k);
    if (!cJSON_IsString(i) || strlen(i->valuestring) >= n) return 0;
    strcpy(out, i->valuestring);
    return 1;
}

static int safe_token(const char *s)   /* tag / file name: no path tricks */
{
    if (!*s || !strcmp(s, ".") || !strcmp(s, "..")) return 0;
    for (; *s; s++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '-' || *s == '_'))
            return 0;
    return 1;
}

static const char *entry(const cJSON *o, const char *k, uint32_t lo, uint32_t hi, struct br_file *f)
{
    const cJSON *e = cJSON_GetObjectItem(o, k), *sz = cJSON_GetObjectItem(e, "size"), *sha = cJSON_GetObjectItem(e, "sha256");
    if (!cJSON_IsObject(e)) return "manifest: entry missing";
    if (!cJSON_IsNumber(sz) || sz->valuedouble < lo || sz->valuedouble > hi) return "manifest: size does not fit";
    if (!cJSON_IsString(sha) || !br_hex32(sha->valuestring, f->sha)) return "manifest: bad SHA-256";
    if (!jstr(e, "file", f->file, sizeof f->file) || !safe_token(f->file)) return "manifest: bad file name";
    f->size = (uint32_t)sz->valuedouble;
    return NULL;
}

const char *br_release_parse(const char *body, const xzg_layout_t *lay, bool solo, struct br_release *r)
{
    char v[24];
    memset(r, 0, sizeof *r);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    if (!j) return "manifest: not JSON";
    snprintf(v, sizeof v, "esp32-%umb%s", lay->flash_mb, xzg_cores_suffix(solo ? 1 : 2));
    r->solo = solo;
    const cJSON *s = cJSON_GetObjectItem(j, "schema"), *var = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItem(j, "variants"), v);
    const cJSON *ldrs = cJSON_GetObjectItem(j, "loaders"), *ldr = cJSON_GetObjectItem(ldrs, "esp32"), *proto = cJSON_GetObjectItem(ldr, "proto"),
                *cores = cJSON_GetObjectItem(ldr, "cores");
    const char *e = NULL;
    if (!cJSON_IsNumber(s) || s->valueint != 2) e = "manifest: unknown schema";
    else if (!jstr(j, "version", r->version, sizeof r->version) || !jstr(j, "tag", r->tag, sizeof r->tag) || !safe_token(r->tag))
        e = "manifest: bad version data";
    else if (solo && (!cJSON_IsObject(var) || !cJSON_IsNumber(cores) || cores->valueint != 1)) e = BR_E_NO_SOLO;
    else if (!cJSON_IsObject(var)) e = "manifest: no firmware for this flash size";
    else if (!cJSON_IsNumber(proto) || proto->valueint < LDR_PROTO) e = "manifest: loader too old";
    else if ((e = entry(ldrs, "esp32", BR_APP_MIN, XZG_LOADER_SIZE, &r->loader)) == NULL &&
             (e = entry(j, "certs", XZG_CERTS_SIZE, XZG_CERTS_SIZE, &r->certs)) == NULL &&
             (e = entry(var, "app", BR_APP_MIN, lay->app_size, &r->app)) == NULL)
        e = entry(var, "fs", lay->webfs_size, lay->webfs_size, &r->fs);
    cJSON_Delete(j);
    return e;
}

int br_url_allowed(const char *url, int allow_http)
{
    if (!url) return 0;
    if (!strncmp(url, "https://", 8) && url[8]) return 1;
    return allow_http && !strncmp(url, "http://", 7) && url[7];
}

const char *br_image_check(const uint8_t *h, size_t len, const char *project)
{
    if (len < BR_HDR_NEED) return "image: header too short";
    if (h[0] != 0xE9) return "image: bad magic (not an ESP app)";
    if (h[1] == 0 || h[1] > 16) return "image: bad segment count";
    if ((h[12] | (h[13] << 8)) != BR_CHIP_ID) return "image: for another chip";
    uint32_t dm = (uint32_t)h[32] | (uint32_t)h[33] << 8 | (uint32_t)h[34] << 16 | (uint32_t)h[35] << 24;
    if (dm != 0xABCD5432u) return "image: no app descriptor";
    char pn[33];
    memcpy(pn, h + 80, 32);
    pn[32] = 0;
    if (strcmp(pn, project ? project : BR_PROJECT_DEF)) return "image: wrong project_name";
    return NULL;
}
