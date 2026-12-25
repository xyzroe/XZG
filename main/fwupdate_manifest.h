#ifndef FWUPDATE_MANIFEST_H
#define FWUPDATE_MANIFEST_H

// Release manifest (manifest.json) parser, schema 2 (docs/OTA_UPDATE.md). Only cJSON, no ESP-IDF headers: unit-tested on
// the host (tools/test/fwupdate_manifest_test.c).
#include <stdio.h>
#include "cJSON.h"
#include "fwupdate_logic.h"
#include "xzg_parts.h"
#include "xzg_cores.h"

#define FWUM_MAX 8192      // largest manifest.json the firmware reads; checked by tools/release/make_release.py
#define FWUM_VARIANT_MAX 24
#define FWUM_APP_MIN (64 * 1024)

typedef struct
{
    char file[64];
    uint32_t size; // 0 = the release does not have it (loader, certs)
    uint8_t sha[32];
} fwum_asset_t;

typedef struct
{
    uint32_t ts;
    char version[40];
    char tag[40];
    char url[128];
    char notes[208];
    char fsRev[48];
    fwum_asset_t app, fs, loader, certs;
    uint8_t loaderProto;
} fwum_t;

// What this board can take
typedef struct
{
    const char *chip;    // CONFIG_IDF_TARGET
    const char *variant; // fwum_variant()
    uint32_t appMax, fsSize, loaderMax, certsSize; // partition sizes, 0 = no such partition
} fwum_board_t;

// Release variant of this board = chip + flash size of the INSTALLED partition table (a 16 MB chip that carries the 8 MB
// table needs the 8 MB files), plus "-octal" for an image built for octal PSRAM, plus "-solo"
// for a chip with one core (cores = of the chip, not of the image: a wrong image is replaced by the next update). "" = foreign table: no release fits.
static inline const char *fwum_variant(char *out, size_t size, const char *chip, bool octal, int cores, uint32_t appSize, uint32_t loaderOff, uint32_t fsOff, uint32_t fsSize)
{
    out[0] = '\0';
    for (unsigned i = 0; i < sizeof(XZG_LAYOUTS) / sizeof(XZG_LAYOUTS[0]); i++)
    {
        const xzg_layout_t *l = &XZG_LAYOUTS[i];
        if (l->app_size == appSize && l->loader_off == loaderOff && l->webfs_off == fsOff && l->webfs_size == fsSize)
        {
            snprintf(out, size, "%s-%umb%s%s", chip, l->flash_mb, octal ? "-octal" : "", xzg_cores_suffix(cores));
        }
    }
    return out;
}

static inline bool fwum_str(const cJSON *o, const char *key, char *out, size_t size)
{
    const cJSON *i = cJSON_GetObjectItem(o, key);
    if (!cJSON_IsString(i))
    {
        return false;
    }
    fwul_copy_utf8(out, i->valuestring, size);
    return strlen(i->valuestring) < size;
}

static inline bool fwum_asset(const cJSON *o, uint32_t min, uint32_t max, fwum_asset_t *a)
{
    const cJSON *size = cJSON_GetObjectItem(o, "size"), *sha = cJSON_GetObjectItem(o, "sha256");
    fwum_asset_t t;
    if (!fwum_str(o, "file", t.file, sizeof(t.file)) || !fwul_file_valid(t.file, sizeof(t.file)) || !cJSON_IsNumber(size) ||
        !(size->valuedouble >= min && size->valuedouble <= max) || !cJSON_IsString(sha) || !fwul_sha_parse(sha->valuestring, t.sha))
    {
        return false;
    }
    t.size = (uint32_t)size->valuedouble;
    *a = t;
    return true;
}

// NULL = fine, else the reason. A bad or missing loader/certs entry only leaves its size 0: it must not block an app update.
static inline const char *fwum_parse(const char *body, const fwum_board_t *b, fwum_t *m)
{
    memset(m, 0, sizeof(*m));
    cJSON *j = cJSON_Parse(body);
    if (!j)
    {
        return "manifest: not JSON";
    }
    const char *err = NULL;
    const cJSON *schema = cJSON_GetObjectItem(j, "schema"), *ts = cJSON_GetObjectItem(j, "ts");
    // Schema 1 with "variants" has the same entries. Its top-level "app"/"fs" are for older firmware and never used here.
    const cJSON *v = b->variant[0] ? cJSON_GetObjectItem(cJSON_GetObjectItem(j, "variants"), b->variant) : NULL;
    const cJSON *fs = cJSON_GetObjectItem(v, "fs");
    char chip[12];
    if (!cJSON_IsNumber(schema) || schema->valueint < 1 || schema->valueint > 2)
    {
        err = "manifest: unknown schema";
    }
    else if (!v)
    {
        err = "this release has no image for this board";
    }
    else if (!fwum_str(v, "chip", chip, sizeof(chip)) || strcmp(chip, b->chip) != 0)
    {
        err = "manifest: wrong chip";
    }
    else if (!cJSON_IsNumber(ts) || !(ts->valuedouble > 0 && ts->valuedouble <= UINT32_MAX) || !fwum_str(j, "version", m->version, sizeof(m->version)) ||
             !fwum_str(j, "tag", m->tag, sizeof(m->tag)) || !fwul_tag_valid(m->tag, sizeof(m->tag)))
    {
        err = "manifest: bad version data";
    }
    else if (!fwum_asset(cJSON_GetObjectItem(v, "app"), FWUM_APP_MIN, b->appMax, &m->app))
    {
        err = "manifest: bad app entry";
    }
    else if (!b->fsSize || !fwum_asset(fs, b->fsSize, b->fsSize, &m->fs) || !fwum_str(fs, "rev", m->fsRev, sizeof(m->fsRev)))
    {
        err = "manifest: bad fs entry"; // the image must have exactly the size of the partition
    }
    else
    {
        m->ts = (uint32_t)ts->valuedouble;
        if (!fwum_str(j, "url", m->url, sizeof(m->url)) || strncmp(m->url, "https://", 8) != 0)
        {
            m->url[0] = '\0';
        }
        fwum_str(j, "notes", m->notes, sizeof(m->notes)); // optional, may be cut
        const cJSON *ldr = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "loaders"), b->chip), *proto = cJSON_GetObjectItem(ldr, "proto"),
                    *cores = cJSON_GetObjectItem(ldr, "cores");
        const char *solo = strstr(b->variant, "-solo"); // one core: only a loader that is a single-core build
        // never go back to a loader that does not know the commands of this firmware
        if (cJSON_IsNumber(proto) && proto->valueint >= LDR_PROTO && proto->valueint < 256 && (!solo || (cJSON_IsNumber(cores) && cores->valueint == 1)) &&
            fwum_asset(ldr, FWUM_APP_MIN, b->loaderMax, &m->loader))
        {
            m->loaderProto = (uint8_t)proto->valueint;
        }
        fwum_asset(cJSON_GetObjectItem(j, "certs"), b->certsSize ? b->certsSize : 1, b->certsSize, &m->certs);
    }
    cJSON_Delete(j);
    return err;
}

#endif
