// Partition names, subtypes and the three flash layouts, shared by the app, the loader and the bridge (tools/bridge).
// Plain C without IDF headers, so host tests can include it. Same values as partitions_{4,8,16}mb.csv: checked by
// tools/test/ptable_test.py. Contract: docs/PARTITIONS.md.
#pragma once
#include <stdint.h>

#define XZG_PART_APP      "app0"
#define XZG_PART_LOADER   "loader"
#define XZG_PART_PERSIST  "persist"    // data that survives every update (Zigbee); NEVER erased by an update
#define XZG_PART_WEBFS    "littlefs"   // web pages, replaced by every FS update
#define XZG_PART_CERTS    "certs"
#define XZG_PART_COREDUMP "coredump"

// Always look a data partition up by label AND subtype. Never take "the first 0x83".
#define XZG_SUB_CERTS     0x40
#define XZG_SUB_PERSIST   0x41
#define XZG_SUB_WEBFS     0x83

#define XZG_PERSIST_BASE  "/persist"   // mount point; Zigbee root is XZG_PERSIST_BASE "/zb"
#define XZG_WEBFS_BASE    "/fs_data"

// Same on every flash size
#define XZG_PTABLE_OFF    0x8000
#define XZG_NVS_OFF       0x9000
#define XZG_NVS_SIZE      0x5000
#define XZG_OTADATA_OFF   0xE000
#define XZG_OTADATA_SIZE  0x2000
#define XZG_APP_OFF       0x10000
#define XZG_LOADER_SIZE   0xC0000
#define XZG_COREDUMP_SIZE 0x1C000
#define XZG_CERTS_SIZE    0x4000
#define XZG_BOOT_OFF_ESP32   0x1000
#define XZG_BOOT_OFF_ESP32S3 0x0

typedef struct {
    uint8_t flash_mb;
    uint32_t app_size, loader_off, persist_off, persist_size, webfs_off, webfs_size, coredump_off, certs_off;
} xzg_layout_t;

static const xzg_layout_t XZG_LAYOUTS[] = {
    // MB  app_size  loader    persist   size      littlefs  size      coredump  certs
    {4,    0x220000, 0x230000, 0x2F0000, 0x40000,  0x330000, 0xB0000,  0x3E0000, 0x3FC000},
    {8,    0x5A0000, 0x5B0000, 0x670000, 0x80000,  0x6F0000, 0xF0000,  0x7E0000, 0x7FC000},
    {16,   0xCA0000, 0xCB0000, 0xD70000, 0x100000, 0xE70000, 0x170000, 0xFE0000, 0xFFC000},
};

// Largest layout that fits a flash of `bytes` (physical size); 4 MB when the size is unknown (0) or smaller.
static inline const xzg_layout_t *xzg_layout_for(uint32_t bytes)
{
    const xzg_layout_t *l = &XZG_LAYOUTS[0];
    for (unsigned i = 1; i < sizeof XZG_LAYOUTS / sizeof XZG_LAYOUTS[0]; i++)
        if (bytes >= (uint32_t)XZG_LAYOUTS[i].flash_mb << 20) l = &XZG_LAYOUTS[i];
    return l;
}
