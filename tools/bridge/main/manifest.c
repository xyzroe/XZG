#include "manifest.h"
#include <string.h>
#include <stdio.h>
#include "cJSON.h"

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

const char *br_manifest_parse(const char *body, struct br_manifest *m)
{
    memset(m, 0, sizeof *m);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    if (!j) return "manifest: not JSON";
    const char *err = NULL;
    const cJSON *schema = cJSON_GetObjectItem(j, "schema"), *ts = cJSON_GetObjectItem(j, "ts");
    const cJSON *app = cJSON_GetObjectItem(j, "app");
    const cJSON *sz = cJSON_GetObjectItem(app, "size"), *sha = cJSON_GetObjectItem(app, "sha256");
    char chip[12];
    if (!cJSON_IsNumber(schema) || schema->valueint != 1) err = "manifest: unknown schema";
    else if (!jstr(j, "chip", chip, sizeof chip) || strcmp(chip, "esp32")) err = "manifest: wrong chip";
    else if (!cJSON_IsNumber(ts) || ts->valuedouble <= 0 || ts->valuedouble > 4294967295.0 ||
             !jstr(j, "version", m->version, sizeof m->version) || !jstr(j, "tag", m->tag, sizeof m->tag) || !safe_token(m->tag))
        err = "manifest: bad version data";
    else if (!cJSON_IsObject(app) || !cJSON_IsNumber(sz) || sz->valuedouble < BR_APP_MIN || sz->valuedouble > BR_APP_MAX ||
             !cJSON_IsString(sha) || !br_hex32(sha->valuestring, m->app_sha))
        err = "manifest: bad app entry";
    else if (!jstr(app, "file", m->app_file, sizeof m->app_file) || !safe_token(m->app_file)) err = "manifest: bad app file";
    else {
        m->ts = (uint32_t)ts->valuedouble;
        m->app_size = (uint32_t)sz->valuedouble;
        if (!jstr(j, "project", m->project, sizeof m->project) || !m->project[0]) strcpy(m->project, BR_PROJECT_DEF);
    }
    cJSON_Delete(j);
    return err;
}

int br_app_url(const char *mu, const struct br_manifest *m, char *out, size_t n)
{
    if (!mu || !m->app_file[0]) return -1;
    const char *slash = strrchr(mu, '/');
    if (!slash) return -1;
    const char *latest = strstr(mu, "/releases/latest/download/");
    int r;
    if (latest && m->tag[0])
        r = snprintf(out, n, "%.*s/releases/download/%s/%s", (int)(latest - mu), mu, m->tag, m->app_file);
    else
        r = snprintf(out, n, "%.*s/%s", (int)(slash - mu), mu, m->app_file);
    return (r < 0 || (size_t)r >= n) ? -1 : 0;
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
