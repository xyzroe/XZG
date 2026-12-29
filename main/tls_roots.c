// TLS roots from the 'certs' partition (tls_roots.h). Format of an esp_crt_bundle (esp_crt_bundle.c, gen_crt_bundle.py):
// u32 offset per root, then per root u16 name_len, u16 key_len, subject DER, SubjectPublicKeyInfo DER; sorted by subject
// (memcmp, the bundle looks issuers up by binary search). Same data as the build-time bundle, only from the partition.
#include "tls_roots.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_crt_bundle.h"
#include "mbedtls/x509_crt.h"
#include "../tools/bridge/main/certs.h"

static const char *TAG = "tls_roots";
static uint8_t *s_bundle; // kept for the lifetime of the app (esp_crt_bundle_set does not copy)
static int s_count;

static int cmp_subject(const void *a, const void *b)
{
    const mbedtls_x509_crt *x = *(mbedtls_x509_crt *const *)a, *y = *(mbedtls_x509_crt *const *)b;
    size_t n = x->subject_raw.len < y->subject_raw.len ? x->subject_raw.len : y->subject_raw.len;
    int c = memcmp(x->subject_raw.p, y->subject_raw.p, n);
    return c ? c : (int)x->subject_raw.len - (int)y->subject_raw.len;
}

static int build(const char *pem)
{
    mbedtls_x509_crt chain;
    mbedtls_x509_crt_init(&chain);
    int bad = mbedtls_x509_crt_parse(&chain, (const unsigned char *)pem, strlen(pem) + 1);
    int n = 0;
    size_t size = 0;
    for (mbedtls_x509_crt *c = &chain; c && c->raw.len; c = c->next, n++)
        size += 8 + c->subject_raw.len + c->MBEDTLS_PRIVATE(pk_raw).len;
    mbedtls_x509_crt **v = n ? calloc(n, sizeof(*v)) : NULL;
    uint8_t *b = n ? malloc(size) : NULL;
    if (v && b)
    {
        int i = 0;
        for (mbedtls_x509_crt *c = &chain; c && c->raw.len; c = c->next)
            v[i++] = c;
        qsort(v, n, sizeof(*v), cmp_subject);
        uint32_t off = 4 * n;
        for (i = 0; i < n; i++)
        {
            const mbedtls_x509_buf *s = &v[i]->subject_raw, *k = &v[i]->MBEDTLS_PRIVATE(pk_raw);
            uint8_t *p = b + off;
            memcpy(b + 4 * i, &off, 4); // little endian
            p[0] = s->len, p[1] = s->len >> 8, p[2] = k->len, p[3] = k->len >> 8;
            memcpy(p + 4, s->p, s->len);
            memcpy(p + 4 + s->len, k->p, k->len);
            off += 4 + s->len + k->len;
        }
        if (esp_crt_bundle_set(b, off) == ESP_OK)
            s_bundle = b, b = NULL, s_count = n;
    }
    free(b);
    free(v);
    mbedtls_x509_crt_free(&chain);
    if (bad)
        ESP_LOGW(TAG, "%d root(s) of the certs partition could not be parsed", bad > 0 ? bad : 1);
    return s_count;
}

static int load(void)
{
    const char *pem = certs_load();
    if (pem)
    {
        unsigned seq = certs_seq();
        build(pem); // a failed reload keeps the roots in use
        ESP_LOGI(TAG, "%d TLS roots from the certs partition (seq %u)", s_count, seq);
    }
    certs_unload(); // the 16 KB partition copy is not needed any more
    if (!s_count)
        ESP_LOGE(TAG, "no TLS roots: the certs partition is empty or invalid, every https download (updates, radio firmware, "
                      "Zigbee library) is refused. Flash the release -full.bin or xzg-certs-<tag>.bin (docs/PARTITIONS.md)");
    return s_count;
}

int tls_roots_init(void) { return s_count ? s_count : load(); }

void tls_roots_reload(void) { load(); }

bool tls_roots_ok(void) { return s_count > 0; }

const char *tls_roots_why(int tls_code, int tls_flags)
{
    if (!s_count)
        return "no TLS roots (certs partition empty)";
    // esp-tls keeps the mbedTLS code negated (0x3000 for -0x3000); the bundle verify callback (esp_crt_bundle) fails
    // with X509_FATAL_ERROR and no flags when no root matches
    int c = tls_code < 0 ? tls_code : -tls_code;
    if (tls_flags || c == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || c == MBEDTLS_ERR_X509_FATAL_ERROR)
        return "untrusted TLS certificate (its root CA is not in the certs partition)";
    return NULL;
}
