// Host test of GET /backup and POST /restore (main/backup.c) for every settings group of main/settings.c, and of the
// lock-out check of the web login group (main/access.c). Built and run by tools/test/restore_test.sh
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include "cJSON.h"
#include "access.h"
#include "settings.h"

// The ESP-IDF side of backup.c: its headers are switched off by their include guards, what it uses is faked here
#define API_H_
#define CONFIG_H
#define BACKUP_H
#define MAX_DEV_ID_LONG 50
#define VERSION "test"
#define ESP_LOGW(tag, ...) ((void)(tag), (void)snprintf(NULL, 0, __VA_ARGS__))
enum { HTTP_GET, HTTP_POST };
enum { HTTPD_400_BAD_REQUEST = 400, HTTPD_408_REQ_TIMEOUT = 408, HTTPD_500_INTERNAL_SERVER_ERROR = 500 };
typedef struct { int unused; } SysVarsStruct, NetworkConfigStruct;
typedef struct { char deviceId[MAX_DEV_ID_LONG]; } SystemConfigStruct;
SystemConfigStruct systemCfg = {"test"};

static int status, restarts;
static char answer[4096]; // body of the last 200
static esp_err_t httpd_resp_send_err(httpd_req_t *r, int code, const char *msg) { (void)r; (void)msg; status = code; return ESP_FAIL; }
static esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s) { (void)r; status = 200; snprintf(answer, sizeof(answer), "%s", s); return ESP_OK; }
static void httpd_resp_set_type(httpd_req_t *r, const char *s) { (void)r; (void)s; }
static void httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v) { (void)r; (void)k; (void)v; }
static int httpd_req_recv(httpd_req_t *r, char *buf, size_t len)   // in small pieces, like a real socket
{
    size_t n = len < 100 ? len : 100;
    memcpy(buf, r->body + r->pos, n);
    r->pos += n;
    return n;
}
esp_err_t access_register(httpd_handle_t s, const httpd_uri_t *u) { (void)s; (void)u; return ESP_OK; }
uint32_t access_req_ip(httpd_req_t *req) { return req->ip; }
static void schedule_restart(void) { restarts++; }

// NVS: namespace "storage", JSON blobs only
#define SLOTS 16
static struct { char key[16]; char *val; } nvs[SLOTS];
typedef int nvs_handle_t;
enum { NVS_READWRITE };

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

// The real lock-out check with the IP list code, cut out of main/access.c
#if !defined(__APPLE__) && !(defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 38))
static size_t strlcpy(char *d, const char *s, size_t n) { return snprintf(d, n, "%s", s); }
#endif
#include "access.inc"

// The groups of main/settings.c: key + restore check, taken from its table by restore_test.sh
static const struct { const char *key; const char *(*check)(cJSON *, uint32_t); } groups[] = {
#include "groups.inc"
};
#define N ((int)(sizeof(groups) / sizeof(groups[0])))
const char *settings_key(int i) { return i < N ? groups[i].key : NULL; }
const char *settings_restore_check(int i, cJSON *o, uint32_t ip) { return groups[i].check ? groups[i].check(o, ip) : NULL; }

#include "../../main/backup.c"

static void put(const char *key, const char *json) { cJSON *j = cJSON_Parse(json); assert(j); saveJsonToNvs(key, j); cJSON_Delete(j); }
static bool is(const char *key, const char *json) { int i = slot(key); return i >= 0 && !strcmp(nvs[i].val, json); }
static void wipe(void) { for (int i = 0; i < SLOTS; i++) { free(nvs[i].val); nvs[i].val = NULL; } }
static int post_from(const char *body, const char *ip)
{
    httpd_req_t r = {.content_len = strlen(body), .body = body, .ip = ip ? inet_addr(ip) : 0};
    status = 0;
    restore_post(&r);
    return status;
}
static int post(const char *body) { return post_from(body, "192.168.1.5"); }

static void test_round_trip(void)
{
    char want[64], file[sizeof(answer)];
    httpd_req_t get = {0};
    for (int i = 0; i < N; i++)
    {
        snprintf(want, sizeof(want), "{\"v\":%d,\"s\":\"a\\\"b\"}", i);
        put(groups[i].key, want);
    }
    put("hw-cand", "[\"UZG-01\"]"); // detection result of this board: no setting, not in the backup
    assert(backup_get(&get) == ESP_OK);
    strcpy(file, answer);
    assert(!strstr(file, "hw-cand"));
    wipe();
    assert(post(file) == 200 && restarts == 1 && !strcmp(answer, "restart"));
    for (int i = 0; i < N; i++)
    {
        snprintf(want, sizeof(want), "{\"v\":%d,\"s\":\"a\\\"b\"}", i);
        if (!is(groups[i].key, want)) { printf("group %s is lost\n", groups[i].key); abort(); }
    }
    // a group missing from the file was at its defaults: erased
    assert(post("{\"format\":\"xzg-backup\",\"cfg\":{\"logCfg\":{\"v\":9}}}") == 200 && restarts == 2);
    for (int i = 0; i < N; i++)
        assert(strcmp(groups[i].key, "logCfg") ? slot(groups[i].key) < 0 : is("logCfg", "{\"v\":9}"));
    // a refused file changes nothing and does not restart
    assert(post("{\"cfg\":{}}") == 400 && post("not json") == 400 && post("") == 400);
    assert(is("logCfg", "{\"v\":9}") && restarts == 2);
}

// A file of release 20261225: these keys must stay restorable for ever; what is no settings group is skipped
static void test_old_file(void)
{
    static const char *const old[] = {"hw-config", "network-config", "system-config", "mqtt-config", "vpn-config", "logCfg",
                                      "accessCfg", "bleCfg", "zbCfg"};
    char body[1024] = "{\"format\":\"xzg-backup\",\"version\":1,\"deviceId\":\"XZG\",\"firmware\":\"20261225\",\"cfg\":{\"hw-cand\":[],\"foreign\":{\"a\":1}";
    for (size_t i = 0; i < sizeof(old) / sizeof(old[0]); i++)
        sprintf(body + strlen(body), ",\"%s\":{\"v\":1}", old[i]);
    strcat(body, "}}");
    wipe();
    assert(post(body) == 200);
    for (size_t i = 0; i < sizeof(old) / sizeof(old[0]); i++)
        assert(is(old[i], "{\"v\":1}"));
    assert(slot("foreign") < 0 && slot("hw-cand") < 0);
}

static bool list_on(const char *lists, const char *ip)
{
    char body[512], want[400];
    snprintf(want, sizeof(want), "{\"authEn\":true,\"user\":\"u\",\"pass\":\"s$h\",%s,\"svc\":1,\"listEn\":true}", lists);
    snprintf(body, sizeof(body), "{\"format\":\"xzg-backup\",\"cfg\":{\"accessCfg\":%s}}", want);
    assert(post_from(body, ip) == 200);
    const bool on = is("accessCfg", want);
    if (!on) // only the switch changes, and the user is told
    {
        strcpy(strstr(want, "\"listEn\""), "\"listEn\":false}");
        assert(is("accessCfg", want));
    }
    assert(on == !strcmp(answer, "restart"));
    return on;
}

static void test_lock_out(void)
{
    const char *me = "192.168.1.5";
    assert(list_on("\"allow\":\"192.168.1.0/24\",\"deny\":\"\"", me));
    assert(!list_on("\"allow\":\"10.0.0.0/8\",\"deny\":\"\"", me));      // backup of another network
    assert(!list_on("\"allow\":\"\",\"deny\":\"192.168.1.5\"", me));
    assert(list_on("\"allow\":\"\",\"deny\":\"192.168.1.6\"", me));
    assert(list_on("\"allow\":\"garbage\",\"deny\":\"\"", me));           // a bad list counts as empty
    assert(!list_on("\"allow\":\"192.168.1.0/24\",\"deny\":\"\"", NULL)); // browser on IPv6: an allow list blocks it
    assert(list_on("\"allow\":\"\",\"deny\":\"10.0.0.1\"", NULL));
}

int main(void)
{
    test_round_trip();
    test_old_file();
    test_lock_out();
    assert(backup_register(NULL) == ESP_OK);
    wipe();
    printf("restore_test: all passed (%d groups)\n", N);
    return 0;
}
