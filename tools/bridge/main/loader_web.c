// LOADER profile web server: status, raw .bin upload into ota_0, recovery actions.
// TODO(S5): upload auth (tok / storage accessCfg check_pass), /ldr/status JSON, localized page (S8).
#include "loader.h"
#include <stdio.h>
#include <string.h>
#include "esp_http_server.h"
#include "net.h"

static esp_err_t h_root(httpd_req_t *r)
{
    char b[256], ip[48];
    net_describe(ip, sizeof ip);
    httpd_resp_set_type(r, "text/html");
    httpd_resp_sendstr_chunk(r, "<!doctype html><meta name=viewport content='width=device-width'><title>XZG loader</title><h3>XZG loader</h3>");
    snprintf(b, sizeof b, "<p>%s | %s | %lu/%lu%s</p>", ip, g_ldr.msg, (unsigned long)g_ldr.done, (unsigned long)g_ldr.total,
             g_ldr.recovery ? " | RECOVERY" : "");
    httpd_resp_sendstr_chunk(r, b);
    /* EN default + RU (owner: only two languages); ?l=ru switches */
    bool ru = strstr(r->uri, "l=ru") != NULL;
    httpd_resp_sendstr_chunk(r, ru ? "<p><a href=/>EN</a> | RU</p>" : "<p>EN | <a href=/?l=ru>RU</a></p>");
    httpd_resp_sendstr_chunk(r, "<input type=file id=f><button onclick=\"fetch('/upload',{method:'POST',body:f.files[0]})"
        ".then(r=>r.text()).then(alert)\">");
    httpd_resp_sendstr_chunk(r, ru ? "Загрузить .bin" : "Upload .bin");
    httpd_resp_sendstr_chunk(r, "</button><form method=post action=/reinstall><button>");
    httpd_resp_sendstr_chunk(r, ru ? "Переустановить последнюю" : "Reinstall last");
    httpd_resp_sendstr_chunk(r, "</button></form><form method=post action=/boot><button>");
    httpd_resp_sendstr_chunk(r, ru ? "Всё равно загрузить" : "Boot anyway");
    httpd_resp_sendstr_chunk(r, "</button></form>");
    return httpd_resp_sendstr_chunk(r, NULL);
}

static esp_err_t h_req(httpd_req_t *r)
{
    if (!g_ldr.busy) g_ldr.req = r->uri[1] == 'b' ? LDR_REQ_BOOT : LDR_REQ_REINSTALL;
    httpd_resp_set_status(r, "303 See Other");
    httpd_resp_set_hdr(r, "Location", "/");
    return httpd_resp_send(r, NULL, 0);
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
    esp_err_t e = ldr_install(up_rd, r, r->content_len, NULL, err, sizeof err);
    ldr_msg(e == ESP_OK ? "upload installed" : "upload failed: %s", err);
    httpd_resp_sendstr(r, g_ldr.msg);
    if (e == ESP_OK) g_ldr.req = LDR_REQ_BOOT;
    return ESP_OK;
}

static esp_err_t h_status(httpd_req_t *r)
{
    char b[200];
    snprintf(b, sizeof b, "{\"msg\":\"%s\",\"done\":%lu,\"total\":%lu,\"busy\":%d,\"recovery\":%d,\"proto\":%d}", g_ldr.msg,
             (unsigned long)g_ldr.done, (unsigned long)g_ldr.total, g_ldr.busy, g_ldr.recovery, LDR_PROTO);
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, b);
}

void ldr_web_start(void)
{
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t s;
    c.stack_size = 8192;
    c.max_uri_handlers = 5;
    if (httpd_start(&s, &c) != ESP_OK) return;
    const httpd_uri_t u[] = {
        {.uri = "/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/", .method = HTTP_GET, .handler = h_root},
        {.uri = "/upload", .method = HTTP_POST, .handler = h_upload},
        {.uri = "/boot", .method = HTTP_POST, .handler = h_req},
        {.uri = "/reinstall", .method = HTTP_POST, .handler = h_req},
    };
    for (int i = 0; i < 5; i++) httpd_register_uri_handler(s, &u[i]);
}
