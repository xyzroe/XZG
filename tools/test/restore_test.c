// Host test of POST /restore (main/backup.c), built and run by tools/test/restore_test.sh
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

// The ESP-IDF side of backup.c: its headers are switched off by their include guards, what it uses is faked here
#define ACCESS_H
#define API_H_
#define CONFIG_H
#define BACKUP_H
#define MAX_DEV_ID_LONG 50
#define VERSION "test"
#define ESP_LOGW(tag, ...) ((void)(tag))
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1 };
typedef struct { size_t content_len; const char *body; size_t pos; } httpd_req_t;
typedef void *httpd_handle_t;
enum { HTTP_GET, HTTP_POST };
typedef struct { const char *uri; int method; esp_err_t (*handler)(httpd_req_t *); } httpd_uri_t;
enum { HTTPD_400_BAD_REQUEST = 400, HTTPD_408_REQ_TIMEOUT = 408, HTTPD_500_INTERNAL_SERVER_ERROR = 500 };
typedef struct { int unused; } SysVarsStruct, NetworkConfigStruct;
typedef struct { char deviceId[MAX_DEV_ID_LONG]; } SystemConfigStruct;
SystemConfigStruct systemCfg = {"test"};

static int status, restarts;
static esp_err_t httpd_resp_send_err(httpd_req_t *r, int code, const char *msg) { (void)r; (void)msg; status = code; return ESP_FAIL; }
static esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s) { (void)r; (void)s; status = 200; return ESP_OK; }
static void httpd_resp_set_type(httpd_req_t *r, const char *s) { (void)r; (void)s; }
static void httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v) { (void)r; (void)k; (void)v; }
static int httpd_req_recv(httpd_req_t *r, char *buf, size_t len)   // in small pieces, like a real socket
{
    size_t n = len < 100 ? len : 100;
    memcpy(buf, r->body + r->pos, n);
    r->pos += n;
    return n;
}
static esp_err_t access_register(httpd_handle_t s, const httpd_uri_t *u) { (void)s; (void)u; return ESP_OK; }
static void schedule_restart(void) { restarts++; }

// NVS: namespace "storage", JSON blobs only
#define SLOTS 16
static struct { char key[16]; char *val; } nvs[SLOTS];
typedef int nvs_handle_t;
typedef int *nvs_iterator_t;
typedef struct { char key[16]; } nvs_entry_info_t;
enum { NVS_READWRITE, NVS_TYPE_BLOB };

static int slot(const char *key)
{
    for (int i = 0; i < SLOTS; i++)
        if (nvs[i].val && !strcmp(nvs[i].key, key)) return i;
    return -1;
}
static esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) { (void)mode; assert(!strcmp(ns, "storage")); *h = 1; return ESP_OK; }
static void nvs_commit(nvs_handle_t h) { (void)h; }
static void nvs_close(nvs_handle_t h) { (void)h; }
static esp_err_t nvs_erase_key(nvs_handle_t h, const char *key)
{
    (void)h;
    int i = slot(key);
    if (i < 0) return ESP_FAIL;
    free(nvs[i].val);
    nvs[i].val = NULL;
    return ESP_OK;
}
static int it_pos;
static esp_err_t nvs_entry_next(nvs_iterator_t *it)
{
    while (++it_pos < SLOTS)
        if (nvs[it_pos].val) { *it = &it_pos; return ESP_OK; }
    *it = NULL;
    return ESP_FAIL;
}
static esp_err_t nvs_entry_find(const char *part, const char *ns, int type, nvs_iterator_t *it)
{
    (void)part; (void)ns; (void)type;
    it_pos = -1;
    return nvs_entry_next(it);
}
static void nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t *info) { strcpy(info->key, nvs[*it].key); }
static void nvs_release_iterator(nvs_iterator_t it) { (void)it; }

void saveJsonToNvs(const char *key, const cJSON *json)
{
    nvs_erase_key(1, key);
    int i = 0;
    while (i < SLOTS && nvs[i].val) i++;
    assert(i < SLOTS && strlen(key) < sizeof(nvs[i].key));
    strcpy(nvs[i].key, key);
    nvs[i].val = cJSON_PrintUnformatted(json);
}
cJSON *loadJsonFromNvs(const char *key) { int i = slot(key); return i < 0 ? NULL : cJSON_Parse(nvs[i].val); }

#include "../../main/backup.c"

static void put(const char *key, const char *json) { cJSON *j = cJSON_Parse(json); assert(j); saveJsonToNvs(key, j); cJSON_Delete(j); }
static bool is(const char *key, const char *json) { int i = slot(key); return i >= 0 && !strcmp(nvs[i].val, json); }
static int post(const char *body)
{
    httpd_req_t r = {.content_len = strlen(body), .body = body};
    status = 0;
    restore_post(&r);
    return status;
}

int main(void)
{
    static const char *const ble = "{\"bleEnbl\":true,\"bleKey\":\"a2V5\",\"bleMode\":1}";
    const char *const keys[] = {hwConfigKey, systemConfigKey, networkConfigKey, mqttConfigKey, vpnConfigKey, logConfigKey};
    const size_t n = sizeof(keys) / sizeof(keys[0]);
    char body[1024] = "{\"format\":\"xzg-backup\",\"version\":1,\"cfg\":{\"bleCfg\":";
    strcat(strcat(body, ble), ",\"unknown\":{\"a\":1}");
    for (size_t i = 0; i < n; i++)
        sprintf(body + strlen(body), ",\"%s\":{\"v\":%d}", keys[i], (int)i);
    strcat(body, "}}");

    // every group of the backup is back, Bluetooth too; a foreign key is not written
    put("bleCfg", "{\"bleEnbl\":false}");
    assert(post(body) == 200 && restarts == 1);
    for (size_t i = 0; i < n; i++)
    {
        char want[16];
        snprintf(want, sizeof(want), "{\"v\":%d}", (int)i);
        assert(is(keys[i], want));
    }
    assert(is("bleCfg", ble));
    assert(slot("unknown") < 0);

    // a group missing from the file was at its defaults: erased
    assert(post("{\"format\":\"xzg-backup\",\"cfg\":{\"logCfg\":{\"v\":9}}}") == 200 && restarts == 2);
    assert(slot("bleCfg") < 0 && slot(mqttConfigKey) < 0 && is(logConfigKey, "{\"v\":9}"));

    // a refused file changes nothing and does not restart
    put("bleCfg", ble);
    assert(post("{\"cfg\":{}}") == 400 && post("not json") == 400 && post("") == 400);
    assert(is("bleCfg", ble) && is(logConfigKey, "{\"v\":9}") && restarts == 2);

    httpd_req_t get = {0};
    assert(backup_get(&get) == ESP_OK && backup_register(NULL) == ESP_OK);
    for (int i = 0; i < SLOTS; i++) free(nvs[i].val);
    puts("restore_test: all passed");
    return 0;
}
