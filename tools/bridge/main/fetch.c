#include "fetch.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_http_client.h"
#include "psa/crypto.h"
#include "flash_writer.h"
#include "http_open.h"
#include "../../../main/xzg_cores.h"

#define MANIFEST_MAX 16384
#define SET_ERR(...) snprintf(err, errlen, __VA_ARGS__)
volatile uint32_t g_fetch_done, g_fetch_total;

static void done(esp_http_client_handle_t h) { esp_http_client_close(h); esp_http_client_cleanup(h); }

esp_err_t fetch_manifest(const char *url, bool allow_http, const xzg_layout_t *lay, struct br_release *m, char *err, int errlen)
{
    err[0] = 0;
    int64_t len = 0;
    esp_http_client_handle_t h = http_open(url, allow_http, &len, err, errlen);
    if (!h) return ESP_FAIL;
    char *body = malloc(MANIFEST_MAX);
    int n = 0, r;
    while (body && n < MANIFEST_MAX - 1 && (r = esp_http_client_read(h, body + n, MANIFEST_MAX - 1 - n)) > 0) n += r;
    done(h);
    if (!body) { SET_ERR("out of memory"); return ESP_ERR_NO_MEM; }
    body[n] = 0;
    const char *why = n >= MANIFEST_MAX - 1 ? "manifest too large" : br_release_parse(body, lay, !fw_dual_core(), m);
    free(body);
    if (why) { SET_ERR("%s", why); return ESP_FAIL; }
    return ESP_OK;
}

static esp_http_client_handle_t open_sized(const char *url, bool allow_http, const struct br_file *f, char *err, int errlen)
{
    err[0] = 0;
    int64_t len = 0;
    esp_http_client_handle_t h = http_open(url, allow_http, &len, err, errlen);
    if (h && len > 0 && len != f->size) {
        SET_ERR("%s: %lu B on the server, manifest says %lu", f->file, (unsigned long)len, (unsigned long)f->size);
        done(h);
        return NULL;
    }
    return h;
}

esp_err_t fetch_probe(const char *url, bool allow_http, const struct br_file *f, char *err, int errlen)
{
    esp_http_client_handle_t h = open_sized(url, allow_http, f, err, errlen);
    if (!h) return ESP_FAIL;
    done(h);
    return ESP_OK;
}

struct rd { esp_http_client_handle_t h; const char *project, *why; uint32_t got; };

static int rd_cb(void *ctx, uint8_t *buf, size_t max)   /* fills max bytes or up to EOF: the first call holds the header */
{
    struct rd *r = ctx;
    size_t n = 0;
    int k = 1;
    while (n < max && (k = esp_http_client_read(r->h, (char *)buf + n, max - n)) > 0) n += k;
    if (k < 0) { r->why = "download interrupted"; return -1; }
    if (!r->got && r->project && (r->why = br_image_check(buf, n, r->project))) return -1;
    if (!r->got && r->project) {
        int cores = fw_dual_core() ? 2 : 1;
        r->why = strcmp(r->project, BR_PROJECT_LDR) ? xzg_app_cores_check(buf, n, cores) : xzg_ldr_cores_check(buf, n, cores);
        if (r->why) return -1;
    }
    g_fetch_done = r->got += n;
    return (int)n;
}

esp_err_t fetch_file(const char *url, bool allow_http, const struct br_file *f, const char *project, uint32_t addr, char *err, int errlen)
{
    g_fetch_done = 0;
    g_fetch_total = f->size;
    struct rd r = {.h = open_sized(url, allow_http, f, err, errlen), .project = project};
    if (!r.h) return ESP_FAIL;
    esp_err_t e = ESP_OK;
    if (addr) e = fw_install(addr, f->size, rd_cb, &r, f->sha);
    else {
        static uint8_t buf[4096];
        uint8_t sha[32]; size_t sl = 0;
        psa_crypto_init();
        psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
        psa_hash_setup(&hs, PSA_ALG_SHA_256);
        for (uint32_t left = f->size; left && e == ESP_OK;) {
            int k = rd_cb(&r, buf, left < sizeof buf ? left : sizeof buf);
            if (k <= 0) { e = ESP_ERR_NOT_FINISHED; break; }
            psa_hash_update(&hs, buf, k);
            left -= k;
        }
        if (psa_hash_finish(&hs, sha, sizeof sha, &sl) != PSA_SUCCESS || (e == ESP_OK && memcmp(sha, f->sha, 32))) e = e ? e : ESP_ERR_INVALID_CRC;
    }
    done(r.h);
    if (e == ESP_OK) return e;
    if (r.why) SET_ERR("%s: %s", f->file, r.why);
    else if (e == ESP_ERR_NOT_FINISHED) SET_ERR("%s: ended after %lu of %lu B", f->file, (unsigned long)r.got, (unsigned long)f->size);
    else if (e == ESP_ERR_INVALID_CRC) SET_ERR("%s: SHA-256 mismatch", f->file);
    else SET_ERR("%s: flash write failed 0x%x", f->file, e);
    return e;
}
