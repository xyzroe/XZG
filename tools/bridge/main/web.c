// GET /: the page (web/bridge.html, gzipped; it polls GET /status). A client that does not accept gzip (curl, test/hw/gate.py) gets the
// same facts as plain HTML without a style: keep its texts, the scripts read them. POST /cancel, POST /retry, test builds: GET /?manifest=<url> (saved to NVS bridge/manifest_url).
#include "bridge.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "nvs.h"
#include "fetch.h"
#include "net.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern const uint8_t page_gz_start[] asm("_binary_bridge_html_gz_start");
extern const uint8_t page_gz_end[] asm("_binary_bridge_html_gz_end");

static void esc(httpd_req_t *r, const char *s)
{
    char b[64]; int n = 0;
    for (; s && *s; s++) {
        const char *e = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : NULL;
        if (n > 50) { httpd_resp_send_chunk(r, b, n); n = 0; }
        if (e) { strcpy(b + n, e); n += strlen(e); } else b[n++] = *s;
    }
    if (n) httpd_resp_send_chunk(r, b, n);
}

/* ,"key":"value" as JSON; the text may change while it is read, it always ends within its buffer */
static void js_str(httpd_req_t *r, const char *key, const char *s)
{
    char b[256]; int n = snprintf(b, sizeof b, ",\"%s\":\"", key);
    for (; s && *s; s++) {
        unsigned char c = *s;
        if (n > (int)sizeof b - 8) { httpd_resp_send_chunk(r, b, n); n = 0; }
        if (c == '"' || c == '\\') { b[n++] = '\\'; b[n++] = c; }
        else if (c < 0x20) n += snprintf(b + n, 8, "\\u%04x", c);
        else b[n++] = c;
    }
    b[n++] = '"';
    httpd_resp_send_chunk(r, b, n);
}

/* "bridge" tells the page that it does not talk to the loader or a firmware, which use the same address later */
static esp_err_t h_status(httpd_req_t *r)
{
    char b[440], ip[48];
    net_describe(ip, sizeof ip);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    snprintf(b, sizeof b, "{\"bridge\":1,\"st\":%d,\"at\":%d,\"dry\":%d,\"cd\":%d,\"cdt\":%d,\"can\":%d,\"cancel\":%d,\"retry\":%d,\"legacy\":%d,\"err\":%d,"
             "\"done\":%lu,\"total\":%lu,\"flash\":%u,\"layout\":%u,\"slot\":%lu,\"size\":%lu,\"ldr\":%lu,\"copy\":%d,\"files\":%d,\"diff\":%d,\"nvs\":%d,\"solo\":%d",
             g_br.st, g_br.at, g_br.dry, g_br.countdown, CONFIG_BRIDGE_COUNTDOWN_S, g_br.st <= BR_COUNTDOWN && g_br.legacy_ok, g_br.cancel, g_br.can_retry, g_br.legacy_ok, g_br.err,
             (unsigned long)g_fetch_done, (unsigned long)g_fetch_total, g_br.facts.flash_mb, g_br.facts.layout_mb, (unsigned long)g_br.facts.slot,
             (unsigned long)g_br.facts.size, (unsigned long)g_br.facts.loader, g_br.facts.copy, g_br.facts.files, g_br.facts.diff, g_br.facts.nvs, g_br.solo);
    httpd_resp_sendstr_chunk(r, b);
    js_str(r, "net", ip);
    js_str(r, "phy", net_phy());
    js_str(r, "ver", g_br.version);
    js_str(r, "bver", esp_app_get_description()->version);
    js_str(r, "murl", g_br.manifest_url);
    js_str(r, "src", g_br.facts.src);
    js_str(r, "msg", g_br.msg);
    js_str(r, "lerr", g_br.last_err);
    js_str(r, "log", g_br.log);
    js_str(r, "imported", g_br.imported);
    httpd_resp_sendstr_chunk(r, "}");
    return httpd_resp_send_chunk(r, NULL, 0);
}

static void reboot_task(void *a) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_restart(); }

static esp_err_t h_root(httpd_req_t *r)
{
    char q[300], v[256];
    if (BR_TEST_BUILD && httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "manifest", v, sizeof v) == ESP_OK) {
        char dec[256]; int j = 0;   /* minimal %XX decode */
        for (int i = 0; v[i] && j < 255; i++) {
            if (v[i] == '%' && v[i + 1] && v[i + 2]) { char hx[3] = {v[i + 1], v[i + 2], 0}; dec[j++] = (char)strtol(hx, NULL, 16); i += 2; }
            else dec[j++] = v[i] == '+' ? ' ' : v[i];
        }
        dec[j] = 0;
        nvs_handle_t n;
        if (g_br.st >= BR_SELFCOPY) {
            httpd_resp_sendstr(r, "too late");
            return ESP_OK;
        }
        if (nvs_open("bridge", NVS_READWRITE, &n) == ESP_OK) {
            if (dec[0]) nvs_set_str(n, "manifest_url", dec); else nvs_erase_key(n, "manifest_url");
            nvs_commit(n); nvs_close(n);
        }
        httpd_resp_sendstr(r, "manifest URL saved, restarting the bridge");
        xTaskCreate(reboot_task, "rb", 2048, NULL, 5, NULL);
        return ESP_OK;
    }
    char ae[64] = "";
    httpd_req_get_hdr_value_str(r, "Accept-Encoding", ae, sizeof ae);   /* cut off when longer: gzip comes first in every browser */
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");   /* loader and firmware answer at the same address later */
    httpd_resp_set_hdr(r, "Vary", "Accept-Encoding");
    if (strstr(ae, "gzip")) {
        httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
        return httpd_resp_send(r, (const char *)page_gz_start, page_gz_end - page_gz_start);
    }
    httpd_resp_sendstr_chunk(r, "<!doctype html><html><head><meta charset=utf-8><meta http-equiv=refresh content=2>"
        "<meta name=viewport content='width=device-width'><title>XZG migration bridge</title>"
        "</head><body><h1>XZG migration bridge</h1><div class=w>");
    httpd_resp_sendstr_chunk(r, BR_WARN_EN "<br><br>" BR_WARN_RU "</div>");
    char b[256], ip[48];
    net_describe(ip, sizeof ip);
    snprintf(b, sizeof b, "<p><b>State:</b> %s%s &nbsp; <b>Network:</b> ", br_sm_name(g_br.st), g_br.dry ? " (DRY RUN: nothing is overwritten)" : "");
    httpd_resp_sendstr_chunk(r, b); esc(r, ip);
    if (g_br.countdown >= 0) {
        snprintf(b, sizeof b, "<p class=w>Point of no return in %d s - cancel now to keep the old firmware / Точка невозврата через %d с</p>", g_br.countdown, g_br.countdown);
        httpd_resp_sendstr_chunk(r, b);
    }
    if (g_fetch_total) {
        snprintf(b, sizeof b, "<p><b>Download:</b> %lu / %lu bytes (%lu%%)</p>", (unsigned long)g_fetch_done, (unsigned long)g_fetch_total,
                 (unsigned long)((uint64_t)g_fetch_done * 100 / g_fetch_total));
        httpd_resp_sendstr_chunk(r, b);
    }
    httpd_resp_sendstr_chunk(r, "<p><b>Message:</b> "); esc(r, g_br.msg);
    httpd_resp_sendstr_chunk(r, "</p><p><b>Firmware:</b> "); esc(r, g_br.version);
    httpd_resp_sendstr_chunk(r, " &nbsp; <b>Manifest:</b> "); esc(r, g_br.manifest_url);
    httpd_resp_sendstr_chunk(r, "</p><p><b>Plan:</b> "); esc(r, g_br.plan);
    if (g_br.st == BR_SELFCOPY)
        httpd_resp_sendstr_chunk(r, "</p><p class=w>Copying the bridge to app0 - do not power off (a power loss here only repeats the copy). / Копирование моста в app0 - не выключайте питание.");
    if (g_br.can_retry)
        httpd_resp_sendstr_chunk(r, "</p><form method=post action=/retry><button>Try again / Попробовать ещё раз</button></form><p>");
    if (g_br.st <= BR_COUNTDOWN && g_br.legacy_ok) {   /* before the point of no return the legacy firmware is intact */
        httpd_resp_sendstr_chunk(r, "</p><form method=post action=/cancel><button>Cancel / Отмена (boot back to the old firmware, nothing changed)</button></form>");
    } else if (g_br.st <= BR_FINISH) {
        httpd_resp_sendstr_chunk(r, "</p><p class=w>POINT OF NO RETURN - do not power off. An interruption before the last step only repeats it; during the last step (less than 1 s) it can make a USB reflash necessary. Afterwards the loader page on this address installs the new firmware (about 2 min). / "
            "ТОЧКА НЕВОЗВРАТА - не выключайте питание. Прерывание до последнего шага лишь повторит его; во время последнего шага (меньше 1 с) может понадобиться прошивка по USB. Затем загрузчик на этом же адресе установит новую прошивку (около 2 мин).</p>");
    }
    httpd_resp_sendstr_chunk(r, "<h3>Log</h3><pre>"); esc(r, g_br.log);
    httpd_resp_sendstr_chunk(r, "</pre><h3>Imported settings (secrets masked)</h3><pre>");
    esc(r, g_br.imported ? g_br.imported : "- (kept as they are)");
    httpd_resp_sendstr_chunk(r, "</pre></body></html>");
    return httpd_resp_send_chunk(r, NULL, 0);
}

static esp_err_t h_cancel(httpd_req_t *r)
{
    if (g_br.st <= BR_COUNTDOWN && g_br.legacy_ok) g_br.cancel = true;   /* ignored after the point of no return */
    httpd_resp_set_status(r, "303 See Other");
    httpd_resp_set_hdr(r, "Location", "/");
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t h_retry(httpd_req_t *r)
{
    if (g_br.can_retry) g_br.retry = true;
    httpd_resp_set_status(r, "303 See Other");
    httpd_resp_set_hdr(r, "Location", "/");
    return httpd_resp_send(r, NULL, 0);
}

void web_start(void)
{
    httpd_handle_t s = NULL;
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.max_uri_handlers = 4;
    c.stack_size = 6144;
    if (httpd_start(&s, &c) != ESP_OK) { printf("bridge: httpd start failed\n"); return; }
    httpd_uri_t u1 = {.uri = "/", .method = HTTP_GET, .handler = h_root};
    httpd_uri_t u2 = {.uri = "/cancel", .method = HTTP_POST, .handler = h_cancel};
    httpd_uri_t u4 = {.uri = "/status", .method = HTTP_GET, .handler = h_status};
    httpd_register_uri_handler(s, &u1);
    httpd_register_uri_handler(s, &u2);
    httpd_uri_t u3 = {.uri = "/retry", .method = HTTP_POST, .handler = h_retry};
    httpd_register_uri_handler(s, &u3);
    httpd_register_uri_handler(s, &u4);
}
