#ifndef OTA_H
#define OTA_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"

typedef enum
{
    IMG_UNKNOWN,
    IMG_APP,
    IMG_FS
} img_type_t;

// Flash writer shared by POST /update and the GitHub updater. The caller holds ota_trylock().
typedef struct
{
    img_type_t type;
    bool in_httpd; // caller runs in the httpd task (the updater does not: it unmounts through the httpd queue)
    const esp_partition_t *part;
    esp_ota_handle_t ota;
    size_t written;
} ota_writer_t;

esp_err_t ota_writer_begin(ota_writer_t *w, img_type_t type, size_t size, bool in_httpd);
esp_err_t ota_writer_write(ota_writer_t *w, const void *data, size_t len);
esp_err_t ota_writer_finish(ota_writer_t *w); // app: validates the image and makes it the boot partition
// App: the boot partition is untouched. FS: the updater path remounts an empty filesystem, the upload path restarts.
void ota_writer_abort(ota_writer_t *w);

// One lock for upload and updater. ota_busy(): it is held (the file manager refuses to modify files then).
bool ota_trylock(void);
void ota_unlock(void);
bool ota_busy(void);
bool ota_fs_offline(void);    // filesystem unmounted for an update
bool ota_fs_incomplete(void); // NVS flag: the last filesystem write did not finish

// POST /update with the raw file as body. Type is detected from content:
// ESP app image (0xE9 magic) -> next OTA slot; LittleFS image -> "littlefs" partition.
// Device restarts after a successful update.
esp_err_t ota_register(httpd_handle_t server);

#endif
