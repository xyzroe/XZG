#include "legacy_lfs.h"
#include <stdio.h>
#include "esp_littlefs.h"
#include "esp_log.h"

static const char *TAG = "legacy_lfs";
#define LEGACY_LFS_BASE "/legacy"
#define LEGACY_LFS_HW LEGACY_LFS_BASE "/configHw.json"

int legacy_lfs_read_hw(char *out, size_t max)
{
    if (!out || max < 2) return -2;
    out[0] = 0;
    esp_vfs_littlefs_conf_t conf = {
        .base_path = LEGACY_LFS_BASE,
        .partition_label = "spiffs",
        .format_if_mount_failed = false, // never touch the legacy volume
        .read_only = true,
        .dont_mount = false,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mount: %s", esp_err_to_name(err));
        return -1;
    }
    int ret = -2;
    FILE *f = fopen(LEGACY_LFS_HW, "rb");
    if (f) {
        size_t n = fread(out, 1, max - 1, f);
        out[n] = 0;
        int more = fgetc(f); // anything left -> truncated
        ret = (more != EOF) ? -3 : (n > 0 ? (int)n : -2);
        fclose(f);
    } else {
        ESP_LOGW(TAG, "%s not found", LEGACY_LFS_HW);
    }
    esp_vfs_littlefs_unregister("spiffs");
    return ret;
}
