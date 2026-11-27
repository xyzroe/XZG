#include "mtproxy.h"
#include "config.h"
#include "cJSON.h"
#include "esp_timer.h"

extern SysVarsStruct vars;
extern ThisConfigStruct hwConfig;

#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"

#include <string.h>

#define TAG "mtproxy"
#define PROXY_BUF 4096

// Must be a DNS name that serves the XZG-MT UI over PLAIN HTTP (no TLS redirect).
// Example: mt-http.xyzroe.cc -> Cloudflare proxied CNAME to xyzroe.github.io,
// SSL mode Full, no Always-Use-HTTPS rule for that hostname.
#define MT_HOST "mt.xyzroe.cc" // GitHub Pages with Enforce-HTTPS OFF (serves plain http)

// GET /mt/<path> -> http://MT_HOST/<path> streamed back to the client.
// Nothing is stored on the device; the browser stays on plain http.
static esp_err_t mt_redirect_handler(httpd_req_t *req)
{
    // "/mt" (no trailing slash) is not matched by the "/mt/*" wildcard and would
    // fall through to the gateway UI; send the browser to the proxied index instead
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/mt/index.html");
    return httpd_resp_sendstr(req, "");
}

static esp_err_t mt_get_handler(httpd_req_t *req)
{
    const char *uri = req->uri + 3; // skip "/mt"
    if (uri[0] == 0 || (uri[0] == '/' && uri[1] == 0))
    {
        // keep the browser path at /mt/index.html so relative asset URLs (css/, js/)
        // resolve under /mt/ and hit this proxy instead of the device filesystem
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "/mt/index.html");
        return httpd_resp_sendstr(req, "");
    }

    esp_http_client_config_t cfg = {
        .host = MT_HOST,
        .port = 80,
        .path = uri,
        .method = HTTP_METHOD_GET,
        .transport_type = HTTP_TRANSPORT_OVER_TCP,
        .buffer_size = PROXY_BUF,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t hc = esp_http_client_init(&cfg);
    if (!hc)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "proxy init failed");
    }
    esp_err_t err = esp_http_client_open(hc, 0);
    int status = err == ESP_OK ? esp_http_client_fetch_headers(hc) : -1;
    if (err != ESP_OK || status <= 0)
    {
        ESP_LOGE(TAG, "upstream failed: %s (status=%d)", esp_err_to_name(err), status);
        esp_http_client_cleanup(hc);
        httpd_resp_set_status(req, "502 Bad Gateway");
        httpd_resp_set_type(req, HTTPD_TYPE_TEXT);
        return httpd_resp_sendstr(req, "upstream unreachable");
    }

    char ctype[48] = "application/octet-stream";
    char *ct_val = NULL;
    if (esp_http_client_get_header(hc, "Content-Type", &ct_val) == ESP_OK && ct_val)
    {
        strlcpy(ctype, ct_val, sizeof(ctype));
    }
    if (strcmp(ctype, "application/octet-stream") == 0)
    {
        // upstream did not tell us the type; derive it from the path extension
        const char *ext = strrchr(uri, '.');
        if (ext)
        {
            if (strcasecmp(ext, ".html") == 0 || strcasecmp(ext, ".htm") == 0)
                strlcpy(ctype, "text/html", sizeof(ctype));
            else if (strcasecmp(ext, ".js") == 0)
                strlcpy(ctype, "text/javascript", sizeof(ctype));
            else if (strcasecmp(ext, ".css") == 0)
                strlcpy(ctype, "text/css", sizeof(ctype));
            else if (strcasecmp(ext, ".svg") == 0)
                strlcpy(ctype, "image/svg+xml", sizeof(ctype));
            else if (strcasecmp(ext, ".png") == 0)
                strlcpy(ctype, "image/png", sizeof(ctype));
            else if (strcasecmp(ext, ".ico") == 0)
                strlcpy(ctype, "image/x-icon", sizeof(ctype));
            else if (strcasecmp(ext, ".json") == 0)
                strlcpy(ctype, "application/json", sizeof(ctype));
        }
    }
    httpd_resp_set_status(req, (status == 404) ? "404 Not Found" : "200 OK");
    httpd_resp_set_type(req, ctype);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    char *buf = malloc(PROXY_BUF);
    if (!buf)
    {
        esp_http_client_cleanup(hc);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    }
    int read_len;
    esp_err_t send_err = ESP_OK;
    while ((read_len = esp_http_client_read(hc, buf, PROXY_BUF)) > 0 && send_err == ESP_OK)
    {
        send_err = httpd_resp_send_chunk(req, buf, read_len);
    }
    if (send_err == ESP_OK)
    {
        httpd_resp_send_chunk(req, NULL, 0);
    }
    free(buf);
    esp_http_client_cleanup(hc);
    return send_err;
}

// GET /mdns?types=serial -> device + port list in the Go-bridge format expected by XZG-MT
static esp_err_t mdns_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    cJSON *root = cJSON_CreateObject();
    cJSON *devs = cJSON_AddArrayToObject(root, "devices");

    cJSON *d1 = cJSON_AddObjectToObject(devs, "x");
    cJSON_AddStringToObject(d1, "name", vars.deviceId);
    cJSON_AddStringToObject(d1, "host", ""); // empty: MT connects to this page origin
    cJSON_AddNumberToObject(d1, "port", 6638);
    cJSON_AddStringToObject(d1, "type", "serial");
    cJSON_AddStringToObject(d1, "protocol", "tcp");
    cJSON_AddStringToObject(d1, "fqdn", "XZG.local");
    cJSON_AddStringToObject(d1, "board", hwConfig.board);
    cJSON_AddStringToObject(d1, "serial_number", vars.deviceId);
    cJSON_AddStringToObject(d1, "radio_type", "znp");

#if SOC_UART_HP_NUM > 2
    if (hwConfig.uart2.uartLink != OFF && hwConfig.uart2.txPin != GPIO_NUM_NC)
    {
        cJSON *d2 = cJSON_AddObjectToObject(devs, "x");
        char n2[64];
        snprintf(n2, sizeof(n2), "%s-U2", vars.deviceId);
        cJSON_AddStringToObject(d2, "name", n2);
        cJSON_AddStringToObject(d2, "host", "");
        cJSON_AddNumberToObject(d2, "port", 6639);
        cJSON_AddStringToObject(d2, "type", "serial");
        cJSON_AddStringToObject(d2, "protocol", "tcp");
        cJSON_AddStringToObject(d2, "fqdn", "XZG.local");
        cJSON_AddStringToObject(d2, "board", hwConfig.board);
        cJSON_AddStringToObject(d2, "serial_number", n2);
        cJSON_AddStringToObject(d2, "radio_type", "znp");
    }
#endif

    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!str)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_sendstr(req, str);
    free(str);
    return ESP_OK;
}

// GET /gl -> exported GPIO/LED control lists (XZG-MT format); empty for now
static esp_err_t gl_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"gpio\":[],\"leds\":[]}");
}

static const httpd_uri_t mdns_uri = {.uri = "/mdns", .method = HTTP_GET, .handler = mdns_handler};
static const httpd_uri_t gl_uri = {.uri = "/gl", .method = HTTP_GET, .handler = gl_handler};
static const httpd_uri_t mt_root_uri = {.uri = "/mt", .method = HTTP_GET, .handler = mt_redirect_handler};
static const httpd_uri_t mt_get_uri = {.uri = "/mt/*", .method = HTTP_GET, .handler = mt_get_handler};

esp_err_t mtproxy_register(httpd_handle_t server)
{
    if (httpd_register_uri_handler(server, &mdns_uri) != ESP_OK ||
        httpd_register_uri_handler(server, &gl_uri) != ESP_OK ||
        httpd_register_uri_handler(server, &mt_root_uri) != ESP_OK)
    {
        return ESP_FAIL;
    }
    return httpd_register_uri_handler(server, &mt_get_uri);
}
