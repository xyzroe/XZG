// Shared by both profiles: open an http(s) URL, follow redirects (GitHub -> CDN), refuse https->http downgrades.
#include "http_open.h"
#include <string.h>
#include <stdio.h>
#include "sdkconfig.h"
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
#include "manifest.h"
#include "../../../main/ghmirror.h"

const char *g_http_roots;
char g_ghm[GHM_MAX];   /* GitHub mirror, domain or https prefix (ldr key "ghm", written by the app); "" = GitHub directly */

#define SET_ERR(...) snprintf(err, errlen, __VA_ARGS__)

/* opens url, follows up to 5 redirects, returns a client positioned at the body (status 200) or NULL */
esp_http_client_handle_t http_open(const char *url, bool allow_http, int64_t *len, char *err, int errlen)
{
    static char mu[LDR_URL_MAX + GHM_MAX];
    static ghm_rel_t rel;   /* one download at a time */
    rel.loc[0] = 0;
    url = ghm_url(g_ghm, url, mu, sizeof mu);   /* GitHub host -> mirror host (main/ghmirror.h) */
    if (!br_url_allowed(url, allow_http)) { SET_ERR("URL not allowed: %.80s", url); return NULL; }
    esp_http_client_config_t c = {
        .url = url, .timeout_ms = 15000, .buffer_size = 4096, .buffer_size_tx = 4096,   /* GitHub CDN redirect URLs are ~1 KB */
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        .crt_bundle_attach = g_http_roots ? NULL : esp_crt_bundle_attach,
#endif
        .cert_pem = g_http_roots, .max_redirection_count = 5, .keep_alive_enable = false,
        .event_handler = ghm_http_event, .user_data = &rel,   /* keeps a relative Location (ghproxy.net) */
    };
#ifndef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    if (!g_http_roots && strncmp(url, "http://", 7)) { SET_ERR("no TLS roots (certs partition empty)"); return NULL; }
#endif
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) { SET_ERR("http init failed"); return NULL; }
    for (int i = 0; i < 6; i++) {
        esp_err_t e = esp_http_client_open(h, 0);
        if (e != ESP_OK) {
            int tc = 0, tf = 0;
            esp_http_client_get_and_clear_last_tls_error(h, &tc, &tf);
            if (tc < 0) tc = -tc;   /* esp-tls keeps the mbedTLS code negated: 0x2700 = -0x2700 */
            if (tf || tc == 0x2700 || tc == 0x3000)   /* X509_CERT_VERIFY_FAILED / X509_FATAL_ERROR (bundle) */
                SET_ERR("untrusted TLS certificate (its root CA is not in the certs partition), tls -0x%x flags 0x%x", tc, tf);
            else
                SET_ERR("connect failed: 0x%x tls -0x%x flags 0x%x", e, tc, tf);   /* mbedTLS code + x509 verify flags */
            break;
        }
        *len = esp_http_client_fetch_headers(h);
        int st = esp_http_client_get_status_code(h);
        if (st == 200) return h;
        if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
            esp_http_client_close(h);
            /* relative Location kept (IDF 6 refuses it), a GitHub CDN target goes to the mirror host as well */
            if (ghm_follow(h, &rel, g_ghm) != ESP_OK) { SET_ERR("bad redirect"); break; }
            static char loc[1024];
            loc[0] = 0;
            esp_http_client_get_url(h, loc, sizeof loc);   /* GitHub -> https CDN; a downgrade to http is refused below */
            if (!allow_http && strncmp(loc, "https://", 8)) { SET_ERR("redirect to non-https refused"); break; }
            continue;
        }
        SET_ERR("HTTP %d", st);
        break;
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    if (!err[0]) SET_ERR("too many redirects");
    return NULL;
}
