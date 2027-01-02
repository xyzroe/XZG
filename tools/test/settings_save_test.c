// saveJsonToNvs (main/config.c) against a fake NVS: see settings_save_test.sh
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

typedef int esp_err_t;
typedef int nvs_handle_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_SIZE = 0x104, ESP_ERR_INVALID_CRC = 0x109,
       ESP_ERR_NVS_NOT_ENOUGH_SPACE = 0x1105, NVS_READWRITE = 1 };
#define ESP_LOGI(tag, ...) ((void)(tag), (void)snprintf(NULL, 0, __VA_ARGS__))
#define ESP_LOGW ESP_LOGI
#define ESP_LOGE ESP_LOGI
static const char *esp_err_to_name(esp_err_t e) { (void)e; return "err"; }

// the fake flash: one blob; knobs to break each step
static char stored[256], stored_key[16];
static size_t stored_len;
static esp_err_t set_err, commit_err;
static int corrupt, short_read, fail_malloc_of, writes, commits, notes;
static char noted[16];

static uint32_t esp_rom_crc32_le(uint32_t c, const uint8_t *p, size_t n)
{
    c = ~c;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1; }
    return ~c;
}
static esp_err_t nvs_open(const char *ns, int m, nvs_handle_t *h) { (void)ns; (void)m; *h = 1; return ESP_OK; }
static void nvs_close(nvs_handle_t h) { (void)h; }
static esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n)
{
    (void)h;
    if (set_err) return set_err;
    assert(n <= sizeof(stored));
    memcpy(stored, v, n); stored_len = n; snprintf(stored_key, sizeof stored_key, "%s", k); writes++;
    return ESP_OK;
}
static esp_err_t nvs_commit(nvs_handle_t h) { (void)h; commits++; return commit_err; }
static esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n)
{
    (void)h; assert(!strcmp(k, stored_key));
    const size_t len = stored_len - (short_read ? 1 : 0);
    if (v) { assert(*n >= len); memcpy(v, stored, len); if (corrupt) ((char *)v)[0] ^= 1; }
    *n = len;
    return ESP_OK;
}
static void settings_err_note(const char *key) { notes++; snprintf(noted, sizeof noted, "%s", key); }
// malloc of exactly this size fails (the read-back buffer)
static void *t_malloc(size_t n) { return fail_malloc_of && n == (size_t)fail_malloc_of ? NULL : malloc(n); }
#define malloc t_malloc
#include "save.inc"
#undef malloc

static void reset(void) { set_err = commit_err = 0; corrupt = short_read = fail_malloc_of = writes = commits = notes = 0; noted[0] = 0; }

int main(void)
{
    cJSON *j = cJSON_Parse("{\"a\":1,\"s\":\"x\"}");
    const size_t len = strlen("{\"a\":1,\"s\":\"x\"}") + 1;
    reset(); // 1. ok, read back equal
    assert(saveJsonToNvs("logCfg", j) == ESP_OK && writes == 1 && commits == 1 && notes == 0);
    assert(!strcmp(stored, "{\"a\":1,\"s\":\"x\"}"));
    reset(); // 2. nothing to print -> NO_MEM, nothing written
    assert(saveJsonToNvs("logCfg", NULL) == ESP_ERR_NO_MEM && writes == 0 && notes == 1 && !strcmp(noted, "logCfg"));
    reset(); // 3. set_blob error: returned, no commit
    set_err = ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    assert(saveJsonToNvs("bleCfg", j) == ESP_ERR_NVS_NOT_ENOUGH_SPACE && commits == 0 && notes == 1 && !strcmp(noted, "bleCfg"));
    reset(); // commit error returned
    commit_err = ESP_FAIL;
    assert(saveJsonToNvs("bleCfg", j) == ESP_FAIL && notes == 1);
    reset(); // 4. other bytes / other length
    corrupt = 1;
    assert(saveJsonToNvs("hw-config", j) == ESP_ERR_INVALID_CRC && notes == 1);
    reset(); short_read = 1;
    assert(saveJsonToNvs("hw-config", j) == ESP_ERR_INVALID_SIZE && notes == 1);
    reset(); // 5. no memory for the read-back: length check only, ok (a wrong CRC is not seen then)
    fail_malloc_of = (int)len; corrupt = 1;
    assert(saveJsonToNvs("hw-config", j) == ESP_OK && notes == 0);
    reset(); short_read = 1; fail_malloc_of = (int)len; // the length is still checked
    assert(saveJsonToNvs("hw-config", j) == ESP_ERR_INVALID_SIZE);
    cJSON_Delete(j);
    printf("settings_save_test: all passed\n");
    return 0;
}
