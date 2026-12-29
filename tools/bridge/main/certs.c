#include "certs.h"
#include "certs_fmt.h"
#include <string.h>
#include <stdlib.h>
#include "esp_partition.h"
#include "psa/crypto.h"

#define CERTS_SUBTYPE 0x40
static uint8_t *s_buf;   /* 2 copies */
static int s_active = -1;

static void sha(const uint8_t *d, size_t n, uint8_t out[32])
{
    size_t l;
    psa_hash_compute(PSA_ALG_SHA_256, d, n, out, 32, &l);
}

static const esp_partition_t *part(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, CERTS_SUBTYPE, "certs");
}

static int read_all(const esp_partition_t *p)
{
    if (!s_buf) s_buf = malloc(2 * CERTS_COPY);
    if (!s_buf || esp_partition_read(p, 0, s_buf, 2 * CERTS_COPY) != ESP_OK) return -1;
    return s_active = certs_pick(s_buf, s_buf + CERTS_COPY, sha);
}

const char *certs_load(void)
{
    const esp_partition_t *p = part();
    if (!p || read_all(p) < 0) return NULL;
    return (const char *)s_buf + s_active * CERTS_COPY + CERTS_HDR;
}

esp_err_t certs_write(const char *pem, size_t n)
{
    const esp_partition_t *p = part();
    if (!p) return ESP_ERR_NOT_FOUND;
    if (n < 2 || n > CERTS_MAX_DATA || pem[n - 1]) return ESP_ERR_INVALID_SIZE;
    int cur = read_all(p);
    if (!s_buf) return ESP_ERR_NO_MEM;
    uint32_t seq = 1;
    if (cur >= 0) memcpy(&seq, s_buf + cur * CERTS_COPY + 8, 4), seq++;
    int dst = cur == 0 ? 1 : 0;
    uint8_t *c = s_buf + dst * CERTS_COPY;   /* build in RAM (the inactive copy is garbage anyway) */
    memset(c, 0xFF, CERTS_COPY);
    struct certs_hdr h = {.magic = CERTS_MAGIC, .ver = CERTS_VER, .hdr_len = CERTS_HDR, .seq = seq, .len = n};
    sha((const uint8_t *)pem, n, h.sha256);
    memcpy(c, &h, sizeof h);
    memcpy(c + CERTS_HDR, pem, n);
    esp_err_t e = esp_partition_erase_range(p, dst * CERTS_COPY, CERTS_COPY);
    if (e == ESP_OK) e = esp_partition_write(p, dst * CERTS_COPY, c, CERTS_HDR + n);
    if (e != ESP_OK) return e;
    return read_all(p) == dst ? ESP_OK : ESP_ERR_INVALID_CRC;   /* read-back + verify; active switches only now */
}

unsigned certs_seq(void)
{
    uint32_t q = 0;
    if (s_buf && s_active >= 0) memcpy(&q, s_buf + s_active * CERTS_COPY + 8, 4);
    return q;
}

void certs_unload(void)
{
    free(s_buf);
    s_buf = NULL;
    s_active = -1;
}
