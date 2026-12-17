// LOADER profile web server: gzipped single-file page (web/loader.html), /status JSON, open .bin upload into ota_0
// (LAN only, no auth by owner decision), /retry ("reinstall last"), /boot ("boot anyway").
#include "loader.h"
#include <stdio.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "net.h"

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
             "\"total\":%lu,\"err\":%d,\"rec\":%d,\"msg\":\"%s\"}", esp_app_get_description()->version, ip, MAC2STR(mac), g_ldr.app,
             g_ldr.busy, g_ldr.ph ? g_ldr.ph : 'i', (unsigned long)g_ldr.done, (unsigned long)g_ldr.total, g_ldr.failed,
             g_ldr.recovery, m);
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

static esp_err_t h_upload(httpd_req_t *r)
{
    char err[80] = "";
    if (g_ldr.busy) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
    g_ldr.ph = 'w';
    esp_err_t e = ldr_install(up_rd, r, r->content_len, NULL, err, sizeof err);
    if (e == ESP_OK) ldr_msg("upload installed");
    else ldr_msg("upload failed: %s", err);
    httpd_resp_sendstr(r, g_ldr.msg);
    if (e == ESP_OK) { g_ldr.app = true; g_ldr.req = LDR_REQ_BOOT; }
    return ESP_OK;
}

void ldr_web_start(void)
{
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t s;
    c.stack_size = 8192;
    c.max_uri_handlers = 5;
    if (httpd_start(&s, &c) != ESP_OK) return;
    const httpd_uri_t u[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_root},
        {.uri = "/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/upload", .method = HTTP_POST, .handler = h_upload},
        {.uri = "/boot", .method = HTTP_POST, .handler = h_req},
        {.uri = "/retry", .method = HTTP_POST, .handler = h_req},
    };
    for (int i = 0; i < 5; i++) httpd_register_uri_handler(s, &u[i]);
}
