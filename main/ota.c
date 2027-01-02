#include "utils/ldr_write_logic.h"
#include "access.h"
#include <string.h>
#include "ota.h"
#include "api.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_littlefs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "fwupdate.h"
#include "utils/fs.h"
#include "xzg_parts.h"
#include <stdatomic.h>

#define OTA_BUF_SIZE 4096
#define FS_PARTITION XZG_PART_WEBFS
#define ERASE_STEP (64 * 1024)

static const char *TAG = "ota";

static img_type_t detect_type(const uint8_t *buf, size_t len)
{
    if (len >= 1 && buf[0] == 0xE9)
    {
        return IMG_APP;
    }
    if (len >= 16 && memcmp(buf + 8, "littlefs", 8) == 0)
    {
        return IMG_FS;
    }
    return IMG_UNKNOWN;
}

static esp_err_t fail(httpd_req_t *req, const char *msg)
{
    ESP_LOGE(TAG, "%s", msg);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, msg);
    return ESP_FAIL;
}

static atomic_bool s_busy, s_writing;
static volatile bool s_fs_off;
static httpd_handle_t s_server;

bool ota_trylock(void) { return !atomic_exchange(&s_busy, true); }
void ota_unlock(void)
{
    atomic_store(&s_writing, false);
    atomic_store(&s_busy, false);
}
bool ota_busy(void) { return atomic_load(&s_busy); }
bool ota_writing(void) { return atomic_load(&s_writing); }
bool ota_fs_offline(void) { return s_fs_off; }

bool ota_fs_incomplete(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("fwu", NVS_READONLY, &h) == ESP_OK)
    {
        nvs_get_u8(h, "fsBad", &v);
        nvs_close(h);
    }
    return v != 0;
}

static void set_fs_incomplete(bool on)
{
    nvs_handle_t h;
    if (nvs_open("fwu", NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_u8(h, "fsBad", on);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void unmount_work(void *arg)
{
    esp_vfs_littlefs_unregister(FS_PARTITION);
    if (arg)
    {
        xSemaphoreGive((SemaphoreHandle_t)arg);
    }
}

// Web handlers read files in the httpd task: unmounting there guarantees that no file is open.
static esp_err_t fs_unmount(bool in_httpd)
{
    s_fs_off = true;
    if (in_httpd)
    {
        unmount_work(NULL);
        return ESP_OK;
    }
    vTaskDelay(pdMS_TO_TICKS(200)); // a running getRootData() (events task) finishes its FS query
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    esp_err_t err = done ? httpd_queue_work(s_server, unmount_work, done) : ESP_ERR_NO_MEM;
    if (err == ESP_OK)
    {
        xSemaphoreTake(done, portMAX_DELAY);
    }
    else
    {
        s_fs_off = false;
    }
    if (done)
    {
        vSemaphoreDelete(done);
    }
    return err;
}

esp_err_t ota_writer_begin(ota_writer_t *w, img_type_t type, size_t size, bool in_httpd)
{
    *w = (ota_writer_t){.type = type, .in_httpd = in_httpd};
    if (type == IMG_LOADER)
    {
        w->part = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        // erased step by step in ota_writer_write(), so the TLS connection does not stall for the whole erase
        if (!w->part || w->part == esp_ota_get_running_partition())
            return ESP_ERR_NOT_FOUND;
        if (size > w->part->size || size <= LDRW_HOLD)
            return ESP_ERR_INVALID_SIZE;
        // header sector last (#373): a cut download leaves no valid-looking header
        w->hdr = malloc(LDRW_HOLD);
        if (!w->hdr)
            return ESP_ERR_NO_MEM;
        w->size = size;
        atomic_store(&s_writing, true);
        return ESP_OK;
    }
    if (type != IMG_FS)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, XZG_SUB_WEBFS, FS_PARTITION);
    if (!part || size > part->size)
    {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t err = fs_unmount(in_httpd);
    if (err != ESP_OK)
    {
        return err;
    }
    w->part = part;
    atomic_store(&s_writing, true);
    set_fs_incomplete(true);
    return esp_partition_erase_range(part, 0, part->size);
}

esp_err_t ota_writer_write(ota_writer_t *w, const void *data, size_t len)
{
    while (w->type == IMG_LOADER && w->erased < w->written + len)
    {
        size_t n = w->part->size - w->erased < ERASE_STEP ? w->part->size - w->erased : ERASE_STEP;
        esp_err_t e = n ? esp_partition_erase_range(w->part, w->erased, n) : ESP_ERR_INVALID_SIZE;
        if (e != ESP_OK)
        {
            return e;
        }
        w->erased += n;
    }
    esp_err_t err = ESP_OK;
    const uint8_t *d = data;
    size_t held = w->type == IMG_LOADER ? ldrw_held(w->written, len, LDRW_HOLD) : 0;
    if (held)
        memcpy(w->hdr + w->written, d, held);
    if (len > held)
        err = esp_partition_write(w->part, w->written + held, d + held, len - held);
    w->written += len;
    if (err == ESP_OK && w->type == IMG_LOADER && w->hdr && ldrw_complete(w->written, w->size))
    {
        err = esp_partition_write(w->part, 0, w->hdr, LDRW_HOLD); // the rest is on flash: now the header
        free(w->hdr);
        w->hdr = NULL;
    }
    return err;
}

esp_err_t ota_writer_finish(ota_writer_t *w)
{
    if (w->type == IMG_FS)
    {
        set_fs_incomplete(false);
        fwu_fs_rev_reload(); // new content: drop the old revision now (the FS stays unmounted until the reboot -> "")
    }
    atomic_store(&s_writing, false);
    if (w->type == IMG_LOADER && w->hdr) // not all of the image arrived: the header was never written
    {
        free(w->hdr);
        w->hdr = NULL;
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

void ota_writer_abort(ota_writer_t *w)
{
    if (w->type == IMG_FS && !w->in_httpd && w->part)
    {
        // drop both superblocks so that the mount formats instead of using a partial image
        esp_partition_erase_range(w->part, 0, 2 * w->part->erase_size);
        s_fs_off = mount_storage("/fs_data") != ESP_OK;
        fwu_fs_rev_reload();
        w->part = NULL;
    }
    if (w->type == IMG_LOADER && w->part && w->erased)
    {
        // the header may already be written (flash verification failed): blank it so the loader reads as damaged
        esp_partition_erase_range(w->part, 0, w->part->erase_size);
    }
    if (w->type == IMG_LOADER)
    {
        free(w->hdr);
        w->hdr = NULL;
    }
    atomic_store(&s_writing, false);
}

static esp_err_t update_inner(httpd_req_t *req)
{
    char *buf = malloc(OTA_BUF_SIZE);
    if (!buf)
    {
        return fail(req, "No memory");
    }

    img_type_t type = IMG_UNKNOWN;
    ota_writer_t w = {0};
    int remaining = req->content_len;
    esp_err_t err = ESP_OK;
    const char *errMsg = NULL;

    ESP_LOGW(TAG, "upload %d bytes", remaining);
    while (remaining > 0)
    {
        int n = httpd_req_recv(req, buf, remaining < OTA_BUF_SIZE ? remaining : OTA_BUF_SIZE);
        if (n == HTTPD_SOCK_ERR_TIMEOUT)
        {
            continue;
        }
        if (n <= 0)
        {
            errMsg = "Receive failed";
            break;
        }

        if (w.written == 0)
        {
            type = detect_type((uint8_t *)buf, n);
            if (type == IMG_APP)
            {
                free(buf);
                ESP_LOGW(TAG, "app upload refused");
                httpd_resp_set_status(req, "409 Conflict");
                httpd_resp_set_hdr(req, "Connection", "close");
                httpd_resp_sendstr(req, "The loader installs the app: POST /app/boot?label=loader with the header X-Confirm: loader, then send the file to its /upload");
                return ESP_FAIL; // close: the body stays unread
            }
            if (type != IMG_UNKNOWN)
            {
                err = ota_writer_begin(&w, type, req->content_len, true);
            }
            else
            {
                errMsg = "Unknown image: expected a littlefs image";
                break;
            }
            if (err != ESP_OK)
            {
                errMsg = "Update init failed";
                break;
            }
            ESP_LOGW(TAG, "write -> %s", w.part->label);
        }

        err = ota_writer_write(&w, buf, n);
        if (err != ESP_OK)
        {
            errMsg = "Write failed";
            break;
        }
        remaining -= n;
    }
    free(buf);

    if (!errMsg && type != IMG_UNKNOWN)
    {
        err = ota_writer_finish(&w);
        if (err != ESP_OK)
        {
            errMsg = "Image validation failed";
        }
    }
    if (errMsg)
    {
        ota_writer_abort(&w);
        ESP_LOGE(TAG, "%s (%s)", errMsg, esp_err_to_name(err));
        if (type == IMG_FS)
        {
            schedule_restart(); // FS unmounted
        }
        return fail(req, errMsg);
    }

    ESP_LOGW(TAG, "OK %u bytes, restart", (unsigned)w.written);
    httpd_resp_sendstr(req, "OK");
    schedule_restart();
    return ESP_OK;
}

static esp_err_t update_handler(httpd_req_t *req)
{
    if (!ota_trylock())
    {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_sendstr(req, "update running");
        return ESP_FAIL; // close: the body stays unread
    }
    esp_err_t r = update_inner(req);
    if (r != ESP_OK)
    {
        ota_unlock(); // after a success the lock stays held until the restart
    }
    return r;
}

esp_err_t ota_register(httpd_handle_t server)
{
    s_server = server;
    static const httpd_uri_t uri = {.uri = "/update", .method = HTTP_POST, .handler = update_handler};
    return access_register(server, &uri);
}
