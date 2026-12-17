#include "fetch.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "psa/crypto.h"
#include "flash_writer.h"
#include "http_open.h"

volatile uint32_t g_fetch_done, g_fetch_total;

#define SET_ERR(...) snprintf(err, errlen, __VA_ARGS__)


esp_err_t fetch_manifest(const char *url, bool allow_http, struct br_manifest *m, char *err, int errlen)
{
    err[0] = 0;
    int64_t len = 0;
    esp_http_client_handle_t h = http_open(url, allow_http, &len, err, errlen);
    if (!h) return ESP_FAIL;
    char *body = calloc(1, 4097);
    int n = 0, r;
    while (body && n < 4096 && (r = esp_http_client_read(h, body + n, 4096 - n)) > 0) n += r;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    if (!body) { SET_ERR("oom"); return ESP_ERR_NO_MEM; }
    const char *why = n >= 4096 ? "manifest too large" : br_manifest_parse(body, m);
    free(body);
    if (why) { SET_ERR("%s", why); return ESP_FAIL; }
    return ESP_OK;
}

esp_err_t fetch_probe_app(const char *url, bool allow_http, const struct br_manifest *m, char *err, int errlen)
{
    err[0] = 0;
    int64_t len = 0;
    esp_http_client_handle_t h = http_open(url, allow_http, &len, err, errlen);
    if (!h) return ESP_FAIL;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    if (len > 0 && len != m->app_size) {
        SET_ERR("Content-Length %lld != manifest size %lu", (long long)len, (unsigned long)m->app_size);
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

struct rd {
    esp_http_client_handle_t h;
    psa_hash_operation_t sha;
    const struct br_manifest *m;
    uint32_t got, limit;   /* limit: bytes still accepted (manifest size) */
    const char *why;
};

/* fw_read_cb: fills max bytes (or up to EOF) so the first call holds the whole header */
static int rd_cb(void *ctx, uint8_t *buf, size_t max)
{
    struct rd *r = ctx;
    size_t n = 0;
    while (n < max) {
        int k = esp_http_client_read(r->h, (char *)buf + n, max - n);
        if (k < 0) { r->why = "download interrupted"; return -1; }
        if (k == 0) break;
        n += k;
    }
    if (n == 0) return 0;
    if (r->got + n > r->limit) { r->why = "file larger than the manifest says"; return -1; }
    if (r->got == 0) {
        const char *w = br_image_check(buf, n, r->m->project);
        if (w) { r->why = w; return -1; }
    }
    psa_hash_update(&r->sha, buf, n);
    r->got += n;
    g_fetch_done = r->got;
    return (int)n;
}

esp_err_t fetch_app(const char *url, bool allow_http, const struct br_manifest *m, const struct fp_plan *plan,
                    uint32_t *out_crc, char *err, int errlen)
{
    err[0] = 0;
    int64_t len = 0;
    g_fetch_done = 0;
    g_fetch_total = m->app_size;
    esp_http_client_handle_t h = http_open(url, allow_http, &len, err, errlen);
    if (!h) return ESP_FAIL;
    if (len > 0 && len != m->app_size) {
        SET_ERR("Content-Length %lld != manifest size %lu", (long long)len, (unsigned long)m->app_size);
        esp_http_client_close(h); esp_http_client_cleanup(h);
        return ESP_ERR_INVALID_SIZE;
    }
    psa_crypto_init();
    struct rd r = {.h = h, .sha = PSA_HASH_OPERATION_INIT, .m = m, .limit = m->app_size};
    psa_hash_setup(&r.sha, PSA_ALG_SHA_256);
    esp_err_t e = ESP_OK;
    if (plan) {
        e = fw_stage(plan, rd_cb, &r, NULL, out_crc);   /* per-sector erase/write/read-back */
    } else {
        static uint8_t buf[4096];
        int k;
        while ((k = rd_cb(&r, buf, sizeof buf)) > 0) {}
        if (k < 0) e = ESP_FAIL;
        if (out_crc) *out_crc = 0;
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    uint8_t sha[32]; size_t sl = 0;
    psa_status_t ps = psa_hash_finish(&r.sha, sha, sizeof sha, &sl);
    if (r.why) { SET_ERR("%s", r.why); return ESP_FAIL; }
    if (e != ESP_OK) { SET_ERR("staging failed: %s", esp_err_to_name(e)); return e; }
    if (r.got != m->app_size) { SET_ERR("short download %lu of %lu", (unsigned long)r.got, (unsigned long)m->app_size); return ESP_ERR_INVALID_SIZE; }
    if (ps != PSA_SUCCESS || memcmp(sha, m->app_sha, 32)) { SET_ERR("SHA-256 mismatch"); return ESP_ERR_INVALID_CRC; }
    return ESP_OK;
}
