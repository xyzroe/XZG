#include "mtproxy.h"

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

static const httpd_uri_t mt_get_uri = {.uri = "/mt/*", .method = HTTP_GET, .handler = mt_get_handler};

esp_err_t mtproxy_register(httpd_handle_t server)
{
    return httpd_register_uri_handler(server, &mt_get_uri);
}
