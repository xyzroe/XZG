#include "access.h"
#include <string.h>
#include "ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_littlefs.h"
#include "esp_timer.h"
#include "esp_system.h"

#define OTA_BUF_SIZE 4096
#define FS_PARTITION "littlefs"

static const char *TAG = "ota";

typedef enum
{
    IMG_UNKNOWN,
    IMG_APP,
    IMG_FS
} img_type_t;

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

static void restart_cb(void *arg)
{
    esp_restart();
}

static void schedule_restart(void)
{
    static esp_timer_handle_t t = NULL;
    const esp_timer_create_args_t args = {.callback = restart_cb, .name = "ota_restart"};
    if (t || esp_timer_create(&args, &t) == ESP_OK)
    {
        esp_timer_start_once(t, 1500 * 1000);
    }
}

static esp_err_t fail(httpd_req_t *req, const char *msg)
{
    ESP_LOGE(TAG, "%s", msg);
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, msg);
    return ESP_FAIL;
}

static volatile bool s_busy;
bool ota_busy(void) { return s_busy; }

static esp_err_t update_inner(httpd_req_t *req)
{
    char *buf = malloc(OTA_BUF_SIZE);
    if (!buf)
    {
        return fail(req, "No memory");
    }

    img_type_t type = IMG_UNKNOWN;
    esp_ota_handle_t ota = 0;
    const esp_partition_t *part = NULL;
    size_t written = 0;
    int remaining = req->content_len;
    esp_err_t err = ESP_OK;
    const char *errMsg = NULL;

    ESP_LOGW(TAG, "Upload started, %d bytes", remaining);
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

        if (written == 0)
        {
            type = detect_type((uint8_t *)buf, n);
            if (type == IMG_APP)
            {
                part = esp_ota_get_next_update_partition(NULL);
                err = part ? esp_ota_begin(part, req->content_len, &ota) : ESP_ERR_NOT_FOUND;
            }
            else if (type == IMG_FS)
            {
                part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, FS_PARTITION);
                if (!part || req->content_len > part->size)
                {
                    err = ESP_ERR_INVALID_SIZE;
                }
                else
                {
                    // Web files are served from this partition: unmount before overwriting
                    esp_vfs_littlefs_unregister(FS_PARTITION);
                    err = esp_partition_erase_range(part, 0, part->size);
                }
            }
            else
            {
                errMsg = "Unknown image: expected app .bin or littlefs image";
                break;
            }
            if (err != ESP_OK)
            {
                errMsg = "Update init failed";
                break;
            }
            ESP_LOGW(TAG, "Writing %s to %s", type == IMG_APP ? "app" : "fs", part->label);
        }

        err = type == IMG_APP ? esp_ota_write(ota, buf, n) : esp_partition_write(part, written, buf, n);
        if (err != ESP_OK)
        {
            errMsg = "Write failed";
            break;
        }
        written += n;
        remaining -= n;
    }
    free(buf);

    if (!errMsg && type == IMG_APP)
    {
        err = esp_ota_end(ota);
        ota = 0;
        if (err == ESP_OK)
        {
            err = esp_ota_set_boot_partition(part);
        }
        if (err != ESP_OK)
        {
            errMsg = "Image validation failed";
        }
    }
    if (ota)
    {
        esp_ota_abort(ota);
    }
    if (errMsg)
    {
        ESP_LOGE(TAG, "%s (%s)", errMsg, esp_err_to_name(err));
        if (type == IMG_FS)
        {
            schedule_restart(); // FS was unmounted, nothing to serve anymore
        }
        return fail(req, errMsg);
    }

    ESP_LOGW(TAG, "Update OK (%u bytes), restarting", (unsigned)written);
    httpd_resp_sendstr(req, "OK");
    schedule_restart();
    return ESP_OK;
}

static esp_err_t update_handler(httpd_req_t *req)
{
    s_busy = true;
    esp_err_t r = update_inner(req);
    s_busy = false;
    return r;
}

esp_err_t ota_register(httpd_handle_t server)
{
    static const httpd_uri_t uri = {.uri = "/update", .method = HTTP_POST, .handler = update_handler};
    return access_register(server, &uri);
}
