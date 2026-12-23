// Release manifest schema 2 (docs/PARTITIONS.md), the part the loader needs: one variant. Pure, cJSON only.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct ldr_file { char file[80]; uint32_t size; uint8_t sha[32]; };
struct ldr_release { char tag[48]; struct ldr_file app, fs; };

// variant: "esp32s3-8mb". NULL = ok, else a static error text.
const char *ldr_manifest_parse(const char *body, const char *variant, struct ldr_release *r);
