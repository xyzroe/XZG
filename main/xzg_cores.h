// CPU cores an image was built for, readable from the first block of the .bin: chip id and project name are the same for the
// dual-core and the single-core build (ESP32-SOLO-1, S0WD), and a dual-core image stops at the start on one core. Shared by
// the app, the loader and the bridge; tools/release/make_release.py checks the record of every release. Host tests:
// tools/bridge/test. Plain C, no IDF headers. Contract: docs/PARTITIONS.md.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define XZG_CORES_MAGIC 0x53524F43u    // "CORS"
#define XZG_CORES_OFF   288            // image header 24 + segment header 8 + esp_app_desc_t 256 (section .rodata_custom_desc)

typedef struct { uint32_t magic; uint8_t cores, rsv[3]; } xzg_cores_desc_t;

// One per image, in a file that is linked anyway; the linker needs "-u xzg_cores_desc" (CMakeLists.txt)
#define XZG_CORES_RECORD(n) \
    const __attribute__((section(".rodata_custom_desc"), used)) xzg_cores_desc_t xzg_cores_desc = {.magic = XZG_CORES_MAGIC, .cores = (n)}

// head = start of the image. 0 = no record: older than 2026-12-25, all those apps are dual-core builds
static inline int xzg_img_cores(const uint8_t *head, size_t len)
{
    xzg_cores_desc_t d;
    if (len < XZG_CORES_OFF + sizeof d) return 0;
    memcpy(&d, head + XZG_CORES_OFF, sizeof d);
    return d.magic == XZG_CORES_MAGIC ? d.cores : 0;
}

// The app has to be built for the number of cores of this chip. NULL = fits, else the reason
static inline const char *xzg_app_cores_check(const uint8_t *head, size_t len, int chip_cores)
{
    int solo = xzg_img_cores(head, len) == 1;
    if (chip_cores == 1) return solo ? NULL : "image: needs two CPU cores, use the -solo build";
    return solo ? "image: single-core build (-solo), not for this chip" : NULL;
}

// Loader and bridge run on both kinds, but only a single-core build of them does
static inline const char *xzg_ldr_cores_check(const uint8_t *head, size_t len, int chip_cores)
{
    return chip_cores == 1 && xzg_img_cores(head, len) != 1 ? "loader: not a single-core build" : NULL;
}

// Release variant = chip + flash size + this
static inline const char *xzg_cores_suffix(int chip_cores) { return chip_cores == 1 ? "-solo" : ""; }
