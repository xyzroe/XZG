// Release manifest + app image header checks for the bridge (pure, host-testable; cJSON only).
// Manifest format: docs/OTA_UPDATE.md (schema 1, chip esp32, ts, version, tag, app{file,size,sha256}, fs{...}).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define BR_APP_MAX       0x190000u   /* target app1 slot (FP_DEST_MAX) */
#define BR_APP_MIN       0x10000u
#define BR_HDR_NEED      112u        /* image header 24 + segment header 8 + app desc up to project_name end */
#ifndef BR_CHIP_ID
#define BR_CHIP_ID       0           /* esp_chip_id_t of the images accepted: 0 = ESP32, 9 = ESP32-S3 (set by CMake) */
#endif
#define BR_PROJECT_DEF   "XZG_esp-idf"

struct br_manifest {
    uint32_t ts, app_size;
    uint8_t app_sha[32];
    char version[48], tag[48], app_file[64], project[32];
};

/* returns NULL on success, else a static error string */
const char *br_manifest_parse(const char *body, struct br_manifest *m);
/* app URL derived from the manifest URL: ".../releases/latest/download/manifest.json" -> ".../releases/download/<tag>/<file>"
   (pins the tag so a release published in between cannot mix files); any other URL: last path segment replaced by file.
   returns 0 ok, -1 too long / bad input */
int br_app_url(const char *manifest_url, const struct br_manifest *m, char *out, size_t out_len);
/* https always allowed; plain http only when allow_http (runtime override for local tests). 1 = allowed */
int br_url_allowed(const char *url, int allow_http);
/* first BR_HDR_NEED bytes of the app image: magic 0xE9, chip id BR_CHIP_ID, segment count 1..16,
   app desc magic 0xABCD5432, project_name == project. NULL ok, else error string */
const char *br_image_check(const uint8_t *hdr, size_t len, const char *project);
/* 64 hex chars -> 32 bytes, 1 ok */
int br_hex32(const char *hex, uint8_t out[32]);
