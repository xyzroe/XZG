// LOADER profile web server: gzipped single-file page (web/loader.html), /status JSON, open .bin upload into ota_0
// (LAN only, no auth by owner decision), /retry ("reinstall last"), /boot ("boot anyway").
#include "loader.h"
#include <stdio.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "net.h"
#include "esp_partition.h"
#include "certs.h"
#include "http_open.h"
#include "psa/crypto.h"
#include <stdlib.h>
#include "nvs.h"
#include "cJSON.h"
#include "sdkconfig.h"

extern const uint8_t page_gz_start[] asm("_binary_loader_html_gz_start");
extern const uint8_t page_gz_end[] asm("_binary_loader_html_gz_end");

static esp_err_t h_root(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
    return httpd_resp_send(r, (const char *)page_gz_start, page_gz_end - page_gz_start);
}

static esp_err_t h_status(httpd_req_t *r)
{
    char b[320], m[100], ip[48], *o = m;
    uint8_t mac[6];
    for (const char *s = g_ldr.msg; *s && o < m + sizeof m - 1; s++) *o++ = (*s == '"' || *s == '\\') ? '\'' : *s;
    *o = 0;
    net_describe(ip, sizeof ip);
    esp_read_mac(mac, ESP_MAC_ETH);
    snprintf(b, sizeof b, "{\"ver\":\"%s\",\"ip\":\"%s\",\"mac\":\"" MACSTR "\",\"app\":%d,\"busy\":%d,\"ph\":\"%c\",\"done\":%lu,"
             "\"total\":%lu,\"err\":%d,\"rec\":%d,\"fs\":\"%s\",\"certs\":%u,\"msg\":\"%s\"}", esp_app_get_description()->version, ip, MAC2STR(mac), g_ldr.app,
             g_ldr.busy, g_ldr.ph ? g_ldr.ph : 'i', (unsigned long)g_ldr.done, (unsigned long)g_ldr.total, g_ldr.failed,
             g_ldr.recovery, g_ldr.fs ? "ok" : "missing", certs_seq(), m);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, b);
}

static esp_err_t h_req(httpd_req_t *r)
{
    if (!g_ldr.busy) g_ldr.req = r->uri[1] == 'b' ? LDR_REQ_BOOT : LDR_REQ_REINSTALL;
    return httpd_resp_sendstr(r, "ok");
}

static int up_rd(void *ctx, uint8_t *b, int max)
{
    int k = httpd_req_recv(ctx, (char *)b, max);
    return k == HTTPD_SOCK_ERR_TIMEOUT ? httpd_req_recv(ctx, (char *)b, max) : k;
}

/* /upload?t=fs: raw littlefs image -> erase + write the littlefs partition (size <= partition), read-back compare */
static esp_err_t fs_upload(httpd_req_t *r, char *err, int errlen)
{
    static uint8_t b[4096], v[4096];
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x83, NULL);
    size_t n = r->content_len, off = 0;
    if (!p || !n || n > p->size || n % 4096) { snprintf(err, errlen, "fs image size %u (max %lu, 4 KB multiple)", (unsigned)n, p ? (unsigned long)p->size : 0); return ESP_ERR_INVALID_SIZE; }
    g_ldr.busy = true; g_ldr.failed = false; g_ldr.ph = 'w'; g_ldr.done = 0; g_ldr.total = n;
    esp_err_t e = esp_partition_erase_range(p, 0, p->size);
    while (e == ESP_OK && off < n) {
        int k = 0, m;
        while (k < (int)sizeof b && off + k < n && (m = up_rd(r, b + k, sizeof b - k)) > 0) k += m;
        if (k <= 0) { e = ESP_FAIL; snprintf(err, errlen, "upload interrupted"); break; }
        if ((e = esp_partition_write(p, off, b, k)) == ESP_OK && (e = esp_partition_read(p, off, v, k)) == ESP_OK && memcmp(b, v, k)) e = ESP_ERR_INVALID_CRC;
        off += k; g_ldr.done = off;
    }
    if (e != ESP_OK && !err[0]) snprintf(err, errlen, "fs write 0x%x", e);
    g_ldr.busy = false; g_ldr.failed = e != ESP_OK; g_ldr.ph = e == ESP_OK ? 'o' : 0;
    return e;
}

static esp_err_t h_upload(httpd_req_t *r)
{
    char err[80] = "";
    if (g_ldr.busy) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
    char q[16] = "";
    bool fs = httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && !strcmp(q, "t=fs");
    g_ldr.ph = 'w';
    esp_err_t e = fs ? fs_upload(r, err, sizeof err) : ldr_install(up_rd, r, r->content_len, NULL, err, sizeof err);
    if (fs) {   /* FS only: stay in the loader, the app upload/boot comes separately */
        if (e == ESP_OK) { ldr_msg("fs image written"); ldr_fs_ok(); if (g_ldr.app) g_ldr.req = LDR_REQ_AUTO; }
        else ldr_msg("fs upload failed: %s", err);
        return httpd_resp_sendstr(r, g_ldr.msg);
    }
    if (e == ESP_OK) ldr_msg("upload installed");
    else ldr_msg("upload failed: %s", err);
    httpd_resp_sendstr(r, g_ldr.msg);
    if (e == ESP_OK) {   /* command done: drop op 2 so a later fallback to factory does not wait for an upload again */
        nvs_handle_t h;
        if (nvs_open("ldr", NVS_READWRITE, &h) == ESP_OK) { nvs_erase_key(h, "op"); nvs_set_u8(h, "state", 2); nvs_commit(h); nvs_close(h); }
        g_ldr.app = true; g_ldr.req = LDR_REQ_AUTO;   /* boots only if the FS is valid */
    }
    return ESP_OK;
}

#ifdef CONFIG_XZG_LDR_TEST_ENDPOINTS
/* POST /certs: body = PEM roots -> certs_write (inactive copy, verify, switch); roots reloaded */
static esp_err_t h_certs(httpd_req_t *r)
{
    size_t n = r->content_len, got = 0;
    char *b = n && n < 8000 ? malloc(n + 1) : NULL;
    if (!b) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "size");
    while (got < n) { int k = httpd_req_recv(r, b + got, n - got); if (k <= 0) break; got += k; }
    b[got] = 0;
    esp_err_t e = got == n ? certs_write(b, n + 1) : ESP_FAIL;
    free(b);
    g_http_roots = certs_load();
    char o[48];
    snprintf(o, sizeof o, "{\"rc\":%d,\"certs\":%u}", e, certs_seq());
    return httpd_resp_sendstr(r, o);
}

/* POST /probe?<url>: TLS/http download check without flashing -> {"st","size","sha"} */
static esp_err_t h_probe(httpd_req_t *r)
{
    char url[300], err[80] = "", o[200], hex[65] = "";
    static uint8_t buf[2048];
    int64_t len = 0;
    uint32_t sz = 0;
    if (httpd_req_get_url_query_str(r, url, sizeof url) != ESP_OK) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "url");
    esp_http_client_handle_t h = http_open(url, false, &len, err, sizeof err);
    if (h) {
        psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
        uint8_t d[32]; size_t dl; int k;
        psa_hash_setup(&hs, PSA_ALG_SHA_256);
        while ((k = esp_http_client_read(h, (char *)buf, sizeof buf)) > 0) { psa_hash_update(&hs, buf, k); sz += k; }
        psa_hash_finish(&hs, d, 32, &dl);
        for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", d[i]);
        esp_http_client_close(h); esp_http_client_cleanup(h);
    }
    snprintf(o, sizeof o, "{\"ok\":%d,\"size\":%lu,\"sha\":\"%s\",\"err\":\"%s\"}", h != NULL, (unsigned long)sz, hex, err);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, o);
}

#endif

/* POST /wifi: JSON {"wifiSsid","wifiPass","ethEnbl"?} merged into storage/network-config (same blob as the app), then reboot */
static esp_err_t h_wifi(httpd_req_t *r)
{
    char b[256];
    int n = r->content_len < sizeof b ? httpd_req_recv(r, b, r->content_len) : -1;
    if (n <= 0) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "size");
    b[n] = 0;
    cJSON *in = cJSON_Parse(b), *cur = NULL;
    const cJSON *ss = cJSON_GetObjectItem(in, "wifiSsid");
    if (!cJSON_IsString(ss) || !ss->valuestring[0]) { cJSON_Delete(in); return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "ssid"); }
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) != ESP_OK) { cJSON_Delete(in); return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "nvs"); }
    size_t l = 0;
    if (nvs_get_blob(h, "network-config", NULL, &l) == ESP_OK && l > 1) {
        char *o = malloc(l);
        if (o && nvs_get_blob(h, "network-config", o, &l) == ESP_OK) cur = cJSON_Parse(o);
        free(o);
    }
    if (!cur) cur = cJSON_CreateObject();
    cJSON_DeleteItemFromObject(cur, "wifiEnbl");
    cJSON_AddTrueToObject(cur, "wifiEnbl");
    for (const char *k[] = {"wifiSsid", "wifiPass", "ethEnbl"}, **p = k; p < k + 3; p++) {
        cJSON *v = cJSON_DetachItemFromObject(in, *p);
        if (v) { cJSON_DeleteItemFromObject(cur, *p); cJSON_AddItemToObject(cur, *p, v); }
    }
    char *js = cJSON_PrintUnformatted(cur);
    esp_err_t e = js ? nvs_set_blob(h, "network-config", js, strlen(js) + 1) : ESP_ERR_NO_MEM;
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    free(js); cJSON_Delete(cur); cJSON_Delete(in);
    httpd_resp_sendstr(r, e == ESP_OK ? "ok" : "fail");
    if (e == ESP_OK) g_ldr.req = LDR_REQ_RESTART;
    return ESP_OK;
}

void ldr_web_start(void)
{
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t s;
    c.stack_size = 8192;
    c.max_uri_handlers = 8;
    if (httpd_start(&s, &c) != ESP_OK) return;
    const httpd_uri_t u[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_root},
        {.uri = "/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/upload", .method = HTTP_POST, .handler = h_upload},
        {.uri = "/boot", .method = HTTP_POST, .handler = h_req},
        {.uri = "/retry", .method = HTTP_POST, .handler = h_req},
        {.uri = "/wifi", .method = HTTP_POST, .handler = h_wifi},
#ifdef CONFIG_XZG_LDR_TEST_ENDPOINTS
        {.uri = "/certs", .method = HTTP_POST, .handler = h_certs},
        {.uri = "/probe", .method = HTTP_POST, .handler = h_probe},
#endif
    };
    for (size_t i = 0; i < sizeof u / sizeof u[0]; i++) httpd_register_uri_handler(s, &u[i]);
}
