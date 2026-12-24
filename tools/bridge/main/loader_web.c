// LOADER profile web server: gzipped single-file page (web/loader.html), GET /status, POST /upload[?t=fs], /boot ("start
// anyway"), /retry (the command again), /last (last good release), /latest (newest release), /wifi.
// Open in the LAN by owner decision, except after a handoff with a token: then every POST needs it (LDR_TOKEN_HDR).
#include "loader.h"
#include <stdio.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "net.h"
#include "certs.h"
#include "http_open.h"
#include "psa/crypto.h"
#include <stdlib.h>
#include "loader_logic.h"
#include "nvs.h"
#include "cJSON.h"
#include "sdkconfig.h"

extern const uint8_t page_gz_start[] asm("_binary_loader_html_gz_start");
extern const uint8_t page_gz_end[] asm("_binary_loader_html_gz_end");

static esp_err_t h_root(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");   /* the app answers at the same address later */
    httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
    return httpd_resp_send(r, (const char *)page_gz_start, page_gz_end - page_gz_start);
}

static esp_err_t h_status(httpd_req_t *r)
{
    char b[720], m[100], ip[48], *o = m;
    uint8_t mac[6];
    for (const char *s = g_ldr.msg; *s && o < m + sizeof m - 1; s++) *o++ = (*s == '"' || *s == '\\') ? '\'' : *s;
    *o = 0;
    net_describe(ip, sizeof ip);
    esp_read_mac(mac, ESP_MAC_ETH);
    snprintf(b, sizeof b, "{\"ver\":\"%s\",\"ip\":\"%s\",\"mac\":\"" MACSTR "\",\"app\":%d,\"busy\":%d,\"ph\":\"%c\",\"done\":%lu,"
             "\"total\":%lu,\"err\":%d,\"rec\":%d,\"fs\":\"%s\",\"certs\":%u,\"proto\":%d,\"auth\":%d,"
             "\"last\":%d,\"op\":%u,\"variant\":\"%s\",\"good\":\"%s\",\"gsha\":\"%s\","
             "\"grel\":%d,\"gsame\":%d,\"crash\":%d,\"msg\":\"%s\"}", esp_app_get_description()->version, ip, MAC2STR(mac), g_ldr.app,
             g_ldr.busy, g_ldr.ph ? g_ldr.ph : 'i', (unsigned long)g_ldr.done, (unsigned long)g_ldr.total, g_ldr.failed,
             g_ldr.recovery, g_ldr.fs ? "ok" : "missing", certs_seq(), LDR_PROTO, g_ldr.tok[0] != 0,
             g_ldr.last, g_ldr.op, g_ldr.variant, g_ldr.gver, g_ldr.gsha, g_ldr.grel, g_ldr.gsame, g_ldr.crash, m);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_sendstr(r, b);
}

static esp_err_t reply(httpd_req_t *r, const char *status, const char *text)
{
    if (status) httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "text/plain");
    return httpd_resp_sendstr(r, text);
}

static bool allowed(httpd_req_t *r)
{
    char t[LDR_TOKEN_LEN + 2] = "";
    if (!g_ldr.tok[0]) return true;
    return httpd_req_get_hdr_value_str(r, LDR_TOKEN_HDR, t, sizeof t) == ESP_OK && ldr_token_ok(g_ldr.tok, t);
}
#define GUARD(r) do { if (!allowed(r)) return reply(r, "401 Unauthorized", "token needed"); } while (0)

static esp_err_t h_req(httpd_req_t *r)
{
    GUARD(r);
    if (g_ldr.busy) return reply(r, "409 Conflict", "busy");
    g_ldr.req = (intptr_t)r->user_ctx;
    return reply(r, NULL, "ok");
}

static int up_rd(void *ctx, uint8_t *b, int max)
{
    int k, n = 0;
    do k = httpd_req_recv(ctx, (char *)b, max); while (k == HTTPD_SOCK_ERR_TIMEOUT && ++n < 4);   /* 4 x 5 s */
    return k;
}

/* body = app image, or with ?t=fs the web FS image. 200 = written and verified, else an error text */
static esp_err_t h_upload(httpd_req_t *r)
{
    char err[80] = "", q[16] = "";
    GUARD(r);
    bool fs = httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && !strcmp(q, "t=fs");
    if (!ldr_claim()) return reply(r, "409 Conflict", "busy");
    g_ldr.ph = 'w';
    esp_err_t e = ldr_install(fs, up_rd, r, r->content_len, NULL, err, sizeof err);
    if (e == ESP_OK) ldr_msg(fs ? "web files installed" : "firmware installed");
    else ldr_msg("upload failed: %s", err);
    if (e == ESP_OK) ldr_uploaded(fs);
    /* web files sent while the loader waits for the firmware: do not start the old app under the user's hands */
    bool go = e == ESP_OK && g_ldr.app && !(fs && g_ldr.op);
    esp_err_t s = reply(r, e == ESP_OK ? NULL : "500 Internal Server Error", g_ldr.msg);
    if (go) g_ldr.req = LDR_REQ_AUTO;   /* starts only if app and web FS are both complete */
    ldr_release();
    return s;
}

#ifdef CONFIG_XZG_LDR_TEST_ENDPOINTS
/* POST /certs: body = PEM roots -> certs_write (inactive copy, verify, switch); roots reloaded */
static esp_err_t h_certs(httpd_req_t *r)
{
    GUARD(r);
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
    GUARD(r);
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
    GUARD(r);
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
    c.max_uri_handlers = 10;
    if (httpd_start(&s, &c) != ESP_OK) return;
    const httpd_uri_t u[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_root},
        {.uri = "/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/upload", .method = HTTP_POST, .handler = h_upload},
        {.uri = "/boot", .method = HTTP_POST, .handler = h_req, .user_ctx = (void *)LDR_REQ_BOOT},
        {.uri = "/retry", .method = HTTP_POST, .handler = h_req, .user_ctx = (void *)LDR_REQ_RETRY},
        {.uri = "/last", .method = HTTP_POST, .handler = h_req, .user_ctx = (void *)LDR_REQ_LAST},
        {.uri = "/latest", .method = HTTP_POST, .handler = h_req, .user_ctx = (void *)LDR_REQ_LATEST},
        {.uri = "/wifi", .method = HTTP_POST, .handler = h_wifi},
#ifdef CONFIG_XZG_LDR_TEST_ENDPOINTS
        {.uri = "/certs", .method = HTTP_POST, .handler = h_certs},
        {.uri = "/probe", .method = HTTP_POST, .handler = h_probe},
#endif
    };
    for (size_t i = 0; i < sizeof u / sizeof u[0]; i++) httpd_register_uri_handler(s, &u[i]);
}
