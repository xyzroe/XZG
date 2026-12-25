#include "access.h"
#include "backup.h"
#include "api.h"
#include "config.h"
#include "const/keys.h"
#include "cJSON.h"
#include "nvs.h"

#define TAG "backup"
#define BACKUP_FORMAT "xzg-backup"
#define BACKUP_MAX 24576

extern SysVarsStruct vars;
extern NetworkConfigStruct networkCfg;
extern SystemConfigStruct systemCfg;
cJSON *loadJsonFromNvs(const char *key);
void saveJsonToNvs(const char *key, const cJSON *json);

// Every config lives in NVS as one JSON blob per key: the backup is simply all of them.
static esp_err_t backup_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject(), *cfg = cJSON_AddObjectToObject(root, "cfg");
    cJSON_AddStringToObject(root, "format", BACKUP_FORMAT);
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, deviceIdKey, systemCfg.deviceId);
    cJSON_AddStringToObject(root, "firmware", VERSION);

    nvs_iterator_t it = NULL;
    for (esp_err_t e = nvs_entry_find("nvs", "storage", NVS_TYPE_BLOB, &it); e == ESP_OK; e = nvs_entry_next(&it))
    {
        nvs_entry_info_t info;
        nvs_entry_info(it, &info);
        cJSON *item = loadJsonFromNvs(info.key);
        if (item)
        {
            cJSON_AddItemToObject(cfg, info.key, item);
        }
    }
    nvs_release_iterator(it);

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

    // Only the known config keys are accepted (the file is user supplied). A key missing from the file was
    // at its defaults when the backup was made, so it is erased: the device ends up exactly as backed up.
    const char *const known[] = {hwConfigKey, systemConfigKey, networkConfigKey, mqttConfigKey, vpnConfigKey, logConfigKey,
                                 "bleCfg" /* bt_proxy_glue.c */};
    nvs_handle_t h;
    nvs_open("storage", NVS_READWRITE, &h);
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
    {
        const cJSON *item = cJSON_GetObjectItem(cfg, known[i]);
        if (cJSON_IsObject(item))
        {
            saveJsonToNvs(known[i], item);
        }
        else
        {
            nvs_erase_key(h, known[i]);
        }
    }
    nvs_commit(h);
    nvs_close(h);
    cJSON_Delete(root);
    ESP_LOGW(TAG, "restored, restart");
    httpd_resp_sendstr(req, "restart");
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
