// Status page: GET / (auto refresh), POST /cancel, GET /?manifest=<url> (runtime override, saved to NVS bridge/manifest_url).
#include "bridge.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_http_server.h"
#include "esp_system.h"
#include "nvs.h"
#include "fetch.h"
#include "net.h"
#include "recovery.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

static void reboot_task(void *a) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_restart(); }

static esp_err_t h_recovery_page(httpd_req_t *r)
{
    char b[256], ip[48];
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(r, "<!doctype html><html><head><meta charset=utf-8><meta http-equiv=refresh content=3>"
        "<meta name=viewport content='width=device-width'><title>XZG recovery</title>"
        "<style>body{font-family:sans-serif;max-width:900px;margin:1em auto;padding:0 1em}"
        ".w{color:#fff;background:#c60;font-size:1.3em;font-weight:bold;padding:.6em;border-radius:6px}"
        "button{font-size:1.2em;padding:.4em 1.2em;margin:.3em 0}</style></head><body><h1>XZG recovery</h1>"
        "<div class=w>The main firmware failed to start twice; recovery mode.<br>"
        "Основная прошивка дважды не смогла запуститься; режим восстановления.</div>");
    net_describe(ip, sizeof ip);
    snprintf(b, sizeof b, "<p><b>Network:</b> %s%s</p>", ip, g_br.dry ? " (DRY RUN: nothing is written)" : "");
    httpd_resp_sendstr_chunk(r, b);
    if (g_fetch_total && g_br.busy) {
        snprintf(b, sizeof b, "<p><b>Download:</b> %lu / %lu bytes (%lu%%)</p>", (unsigned long)g_fetch_done, (unsigned long)g_fetch_total,
                 (unsigned long)((uint64_t)g_fetch_done * 100 / g_fetch_total));
        httpd_resp_sendstr_chunk(r, b);
    }
    httpd_resp_sendstr_chunk(r, "<p><b>Message:</b> "); esc(r, g_br.msg);
    httpd_resp_sendstr_chunk(r, "</p><p><b>Firmware:</b> "); esc(r, g_br.version);
    httpd_resp_sendstr_chunk(r, " &nbsp; <b>Manifest:</b> "); esc(r, g_br.manifest_url);
    if (g_br.busy || g_br.req) {
        httpd_resp_sendstr_chunk(r, "</p><p class=w>Working - do not power off (a power loss here only returns to this page). / Идёт работа - не выключайте питание.</p>");
    } else {
        httpd_resp_sendstr_chunk(r, "</p><form method=post action=/reinstall><button>Download and reinstall main firmware / Скачать и переустановить основную прошивку</button></form>"
            "<form method=post action=/retry><button>Try main firmware again / Запустить основную прошивку ещё раз</button></form>");
    }
    httpd_resp_sendstr_chunk(r, "</body></html>");
    return httpd_resp_send_chunk(r, NULL, 0);
}

static esp_err_t h_req(httpd_req_t *r)
{
    if (g_br.recovery && !g_br.busy && !g_br.req)
        g_br.req = strcmp(r->uri, "/retry") ? BR_REQ_REINSTALL : BR_REQ_RETRY;
    httpd_resp_set_status(r, "303 See Other");
    httpd_resp_set_hdr(r, "Location", "/");
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t h_root(httpd_req_t *r)
{
    char q[300], v[256];
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "manifest", v, sizeof v) == ESP_OK) {
        char dec[256]; int j = 0;   /* minimal %XX decode */
        for (int i = 0; v[i] && j < 255; i++) {
            if (v[i] == '%' && v[i + 1] && v[i + 2]) { char hx[3] = {v[i + 1], v[i + 2], 0}; dec[j++] = (char)strtol(hx, NULL, 16); i += 2; }
            else dec[j++] = v[i] == '+' ? ' ' : v[i];
        }
        dec[j] = 0;
        nvs_handle_t n;
        if (!g_br.recovery && g_br.st >= BR_SELFCOPY && g_br.st != BR_FAILED) {
            httpd_resp_sendstr(r, "too late: staging started (point of no return)");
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
    if (g_br.recovery) return h_recovery_page(r);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(r, "<!doctype html><html><head><meta charset=utf-8><meta http-equiv=refresh content=2>"
        "<meta name=viewport content='width=device-width'><title>XZG migration bridge</title>"
        "<style>body{font-family:sans-serif;max-width:900px;margin:1em auto;padding:0 1em}"
        ".w{color:#fff;background:#c00;font-size:1.6em;font-weight:bold;padding:.6em;border-radius:6px}"
        "pre{white-space:pre-wrap;overflow-wrap:anywhere;word-break:break-all;background:#eee;padding:.5em;font-size:.8em}button{font-size:1.3em;padding:.4em 1.5em}</style>"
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
    if (g_br.st <= BR_COUNTDOWN && g_br.legacy_ok) {   /* before the point of no return the legacy firmware is intact */
        httpd_resp_sendstr_chunk(r, "</p><form method=post action=/cancel><button>Cancel / Отмена (boot back to the old firmware, nothing changed)</button></form>");
    } else if (g_br.st <= BR_FINISH) {
        httpd_resp_sendstr_chunk(r, "</p><p class=w>POINT OF NO RETURN - do not power off (the final step can take up to ~1 min). If it is interrupted anyway, the device may end in a reboot loop or boot the old firmware with lost settings; recovery is then by USB flashing. / ТОЧКА НЕВОЗВРАТА - не выключайте питание (последний шаг может длиться до ~1 мин). Если он всё же прервётся, возможны циклические перезагрузки или запуск старой прошивки без настроек; восстановление - прошивка по USB.</p>");
    }
    httpd_resp_sendstr_chunk(r, "<h3>Imported settings (secrets masked)</h3><pre>");
    esc(r, g_br.imported ? g_br.imported : "-");
    httpd_resp_sendstr_chunk(r, "</pre></body></html>");
    return httpd_resp_send_chunk(r, NULL, 0);
}

static esp_err_t h_cancel(httpd_req_t *r)
{
    if (g_br.st <= BR_COUNTDOWN) g_br.cancel = true;   /* ignored after the point of no return */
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
    httpd_register_uri_handler(s, &u1);
    httpd_uri_t u3 = {.uri = "/reinstall", .method = HTTP_POST, .handler = h_req};
    httpd_uri_t u4 = {.uri = "/retry", .method = HTTP_POST, .handler = h_req};
    httpd_register_uri_handler(s, &u2);
    httpd_register_uri_handler(s, &u3);
    httpd_register_uri_handler(s, &u4);
}
