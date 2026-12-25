// Release manifest (schema 2, docs/PARTITIONS.md) as the bridge needs it, and image header checks shared with the loader
// (pure, host-testable; cJSON only).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../main/ldr_proto.h"
#include "../../../main/xzg_parts.h"

#define BR_APP_MIN       0x10000u
#define BR_HDR_NEED      112u        /* image header 24 + segment header 8 + app desc up to project_name end */
#ifndef BR_CHIP_ID
#define BR_CHIP_ID       0           /* esp_chip_id_t of the images accepted: 0 = ESP32, 9 = ESP32-S3 (set by CMake) */
#endif
#define BR_PROJECT_DEF   "XZG_esp-idf"
#define BR_PROJECT_LDR   "xzg_loader"

struct br_file { char file[80]; uint32_t size; uint8_t sha[32]; };
struct br_release { char version[48], tag[48]; struct br_file loader, certs, app, fs; bool solo; };

/* Files for an ESP32 with this layout; every size must fit its partition. NULL on success, else a static error string.
   solo: chip with one CPU core. Only a "-solo" variant fits it, and only with a loader that is a single-core build */
#define BR_E_NO_SOLO "this release has no firmware for a single-core ESP32"
const char *br_release_parse(const char *body, const xzg_layout_t *lay, bool solo, struct br_release *r);
/* https always allowed; plain http only when allow_http (runtime override for local tests). 1 = allowed */
int br_url_allowed(const char *url, int allow_http);
/* first BR_HDR_NEED bytes of the app image: magic 0xE9, chip id BR_CHIP_ID, segment count 1..16,
   app desc magic 0xABCD5432, project_name == project. NULL ok, else error string */
const char *br_image_check(const uint8_t *hdr, size_t len, const char *project);
/* 64 hex chars -> 32 bytes, 1 ok */
int br_hex32(const char *hex, uint8_t out[32]);
