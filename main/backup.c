#include "access.h"
#include "backup.h"
#include "ble_glue.h"
#include "api.h"
#include "config.h"
#include "const/keys.h"
#include "cJSON.h"
#include "nvs.h"

#define TAG "backup"
#define BACKUP_FORMAT "xzg-backup"
#define BACKUP_MAX 40960 // settings + 32 Bluetooth devices

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;

// The backup is the NVS blob of every settings group (settings.c) and the devices of the Bluetooth parser
static esp_err_t backup_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject(), *cfg = cJSON_AddObjectToObject(root, "cfg");
    cJSON_AddStringToObject(root, "format", BACKUP_FORMAT);
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, deviceIdKey, systemCfg.deviceId);
    cJSON_AddStringToObject(root, "firmware", VERSION);

    const char *key;
    for (int i = 0; (key = settings_key(i)); i++)
    {
        cJSON *item = loadJsonFromNvs(key);
        if (item) // else never saved: defaults
        {
            cJSON_AddItemToObject(cfg, key, item);
        }
    }

    char *ble = ble_glue_export();
    if (ble)
    {
        cJSON_AddRawToObject(root, "bleDevices", ble);
        free(ble);
    }

    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!str)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    char hdr[MAX_DEV_ID_LONG + 48];
    snprintf(hdr, sizeof(hdr), "attachment; filename=\"%s-backup.json\"", systemCfg.deviceId);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Content-Disposition", hdr);
    esp_err_t err = httpd_resp_sendstr(req, str);
    free(str);
    return err;
}

static esp_err_t restore_post(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > BACKUP_MAX)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad size");
    }
    char *body = malloc(req->content_len + 1);
    if (!body)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    for (size_t got = 0; got < req->content_len;)
    {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0)
        {
            free(body);
            return httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "recv");
        }
        got += n;
    }
    body[req->content_len] = 0;
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *fmt = cJSON_GetObjectItem(root, "format"), *cfg = cJSON_GetObjectItem(root, "cfg");
    if (!cJSON_IsString(fmt) || strcmp(fmt->valuestring, BACKUP_FORMAT) || !cJSON_IsObject(cfg))
    {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "not an XZG backup");
    }

    const char *key, *note = NULL;
    const cJSON *devices = cJSON_GetObjectItem(root, "bleDevices"); // first: bad ones refuse the file before anything is written
    char *ble = devices ? cJSON_PrintUnformatted(devices) : NULL;
    esp_err_t err = devices && !ble ? ESP_ERR_NO_MEM : ble_glue_import(ble);
    free(ble);
    if (err == ESP_ERR_INVALID_ARG)
    {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad bleDevices");
    }
    if (err != ESP_OK)
    {
        note = "Bluetooth devices were not restored";
    }

    // Only the settings groups are accepted (the file is user supplied). A group missing from the file was
    // at its defaults when the backup was made, so it is erased: the device ends up exactly as backed up.
    nvs_handle_t h;
    char failed[112] = "";
    nvs_open("storage", NVS_READWRITE, &h);
    ipu_addr_t reqIp;
    const bool have_ip = access_req_ip(req, &reqIp);
    for (int i = 0; (key = settings_key(i)); i++)
    {
        cJSON *item = cJSON_GetObjectItem(cfg, key);
        if (cJSON_IsObject(item))
        {
            const char *t = settings_restore_check(i, item, have_ip ? &reqIp : NULL);
            note = t ? t : note;
            if (saveJsonToNvs(key, item) != ESP_OK)
            {
                const size_t n = strlen(failed);
                snprintf(failed + n, sizeof(failed) - n, "%s%s", n ? "," : "", key);
            }
        }
        else
        {
            nvs_erase_key(h, key);
        }
    }
    nvs_commit(h);
    nvs_close(h);
    cJSON_Delete(root);
    if (failed[0]) // no restart: the device keeps running on its RAM config; the groups listed are not (fully) stored
    {
        char msg[176];
        snprintf(msg, sizeof(msg), "saveFailed:%s (groups missing in the file are erased)", failed);
        ESP_LOGE(TAG, "restore: %s", msg);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, msg);
    }
    ESP_LOGW(TAG, "restored, restart. %s", note ? note : "");
    char ans[160];
    snprintf(ans, sizeof(ans), "restart%s%s", note ? ": " : "", note ? note : "");
    httpd_resp_sendstr(req, ans);
    schedule_restart();
    return ESP_OK;
}

esp_err_t backup_register(httpd_handle_t server)
{
    static const httpd_uri_t get = {.uri = "/backup", .method = HTTP_GET, .handler = backup_get};
    static const httpd_uri_t post = {.uri = "/restore", .method = HTTP_POST, .handler = restore_post};
    esp_err_t err = access_register(server, &get);
    return err ? err : access_register(server, &post);
}
