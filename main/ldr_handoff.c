// App side of the app <-> loader handoff (plan §3, §6): write the NVS "ldr" v1 command, boot the factory loader,
// and after the next boot publish the loader's result (log + GET /api/loader/status), then clear it (keeping last_*).
#include "ldr_handoff.h"
#include "access.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <string.h>

static const char *TAG = "ldr";
static ldr_result_t s_res = {.state = LDR_ST_NONE};

static const esp_partition_t *factory(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
}

bool ldr_supported(void) { return factory() != NULL; }

void ldr_handoff_init(void)
{
    s_res.supported = ldr_supported();
    if (!s_res.supported)
        return;
    nvs_handle_t h;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    size_t l = sizeof s_res.lver;
    nvs_get_u8(h, "lproto", &s_res.lproto);
    if (nvs_get_str(h, "lver", s_res.lver, &l) != ESP_OK)
        s_res.lver[0] = 0;
    s_res.present = nvs_get_u8(h, "state", &s_res.state) == ESP_OK;
    if (s_res.present) {
        l = sizeof s_res.msg;
        nvs_get_u8(h, "op", &s_res.op);
        nvs_get_u8(h, "tries", &s_res.tries);
        nvs_get_i32(h, "err", &s_res.err);
        nvs_get_u32(h, "seq", &s_res.seq);
        if (nvs_get_str(h, "msg", s_res.msg, &l) != ESP_OK)
            s_res.msg[0] = 0;
        ESP_LOGW(TAG, "loader %s result: %s err=%ld tries=%u seq=%lu %s", s_res.lver, ldr_phase(&s_res), (long)s_res.err, s_res.tries,
                 (unsigned long)s_res.seq, s_res.msg);
        // §6: after publishing, erase everything except last_* (and the loader's own lproto/lver)
        static const char *keys[] = {"ver", "op", "url", "size", "sha", "tok", "seq", "tries", "state", "err", "msg"};
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
            nvs_erase_key(h, keys[i]);
        nvs_commit(h);
    }
    nvs_close(h);
}

esp_err_t ldr_handoff_start(const ldr_cmd_t *c, const char **why)
{
    const char *bad = ldr_cmd_check(c);
    const esp_partition_t *f = factory();
    if (!bad && !f)
        bad = "loader not present";
    if (why)
        *why = bad;
    if (bad)
        return f ? ESP_ERR_INVALID_ARG : ESP_ERR_NOT_SUPPORTED;
    nvs_handle_t h;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e != ESP_OK)
        return e;
    static const char *keys[] = {"url", "size", "sha", "tok", "tries", "err", "msg"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        nvs_erase_key(h, keys[i]);
    e = nvs_set_u8(h, "ver", LDR_PROTO);
    if (!e && c->url[0]) e = nvs_set_str(h, "url", c->url);
    if (!e && c->size) e = nvs_set_u32(h, "size", c->size);
    if (!e && c->has_sha) e = nvs_set_blob(h, "sha", c->sha, 32);
    if (!e) e = nvs_set_u32(h, "seq", c->seq);
    if (!e) e = nvs_set_u8(h, "state", LDR_ST_PENDING);
    if (!e) e = nvs_set_u8(h, "op", c->op);   // last: op makes the command live
    if (!e) e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK)
        e = esp_ota_set_boot_partition(f);   // also invalidates otadata -> factory
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "handoff failed: %s", esp_err_to_name(e));
        return e;
    }
    ESP_LOGW(TAG, "handoff op=%u seq=%lu, rebooting into loader", c->op, (unsigned long)c->seq);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return ESP_OK;
}

void ldr_get_result(ldr_result_t *out) { *out = s_res; }

const char *ldr_version(void)
{
    static char v[33];
    if (!v[0])
    {
        esp_app_desc_t d;
        const esp_partition_t *f = factory();
        if (f && esp_ota_get_partition_description(f, &d) == ESP_OK)
            strlcpy(v, d.version, sizeof(v));
        else
            strlcpy(v, f ? "none" : "unsupported", sizeof(v));
    }
    return v;
}

static esp_err_t status_get(httpd_req_t *req)
{
    char b[320];
    ldr_status_json(&s_res, b, sizeof b);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, b);
}

esp_err_t ldr_handoff_register(httpd_handle_t server)
{
    static const httpd_uri_t u = {.uri = "/api/loader/status", .method = HTTP_GET, .handler = status_get};
    return access_register(server, &u);
}
