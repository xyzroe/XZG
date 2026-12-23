// LOADER: the only code that writes partitions. Targets are found by label AND subtype (xzg_parts.h); `persist` is never
// opened here. Host test on an emulated flash: test/test_loader_install.c.
#include "loader.h"
#include <string.h>
#include <stdlib.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "psa/crypto.h"
#include "manifest.h"
#include "loader_logic.h"

#define BLK 4096
static uint8_t s_buf[BLK];   /* only for the holder of g_ldr.busy */

const esp_partition_t *ldr_app_part(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, XZG_PART_APP);
}
const esp_partition_t *ldr_fs_part(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, XZG_SUB_WEBFS, XZG_PART_WEBFS);
}

bool ldr_claim(void) { return !__atomic_exchange_n(&g_ldr.busy, true, __ATOMIC_ACQ_REL); }
void ldr_release(void) { __atomic_store_n(&g_ldr.busy, false, __ATOMIC_RELEASE); }

/* The installer writes the superblock pair last, so its magic means the image is complete. An FS written by the app or
   over USB passes as well. */
bool ldr_fs_ok(void)
{
    const esp_partition_t *p = ldr_fs_part();
    char m[8];
    bool ok = false;
    for (int b = 0; p && b < 2 && !ok; b++)
        ok = esp_partition_read(p, b * BLK + 8, m, 8) == ESP_OK && !memcmp(m, "littlefs", 8);
    return g_ldr.fs = ok;
}

static int fill(ldr_read_cb cb, void *ctx, uint8_t *b, int want)
{
    int n = 0, k;
    while (n < want && (k = cb(ctx, b + n, want - n)) > 0) n += k;
    return n;
}

static void begin(uint32_t size)
{
    g_ldr.failed = false; g_ldr.done = 0; g_ldr.total = size;
    if (g_ldr.ph != 'd') g_ldr.ph = 'w';
}
static esp_err_t end(esp_err_t e)
{
    g_ldr.failed = e != ESP_OK;
    g_ldr.ph = e == ESP_OK ? 'o' : 0;
    return e;
}

esp_err_t ldr_install(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen)
{
    const esp_partition_t *p = ldr_app_part();
    esp_ota_handle_t oh = 0;
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    esp_err_t e = ESP_FAIL;
    begin(size);
    if (!p || size > p->size) { snprintf(err, errlen, "image does not fit"); return end(ESP_ERR_INVALID_SIZE); }
    psa_hash_setup(&hs, PSA_ALG_SHA_256);
    for (int n; (n = fill(cb, ctx, s_buf, BLK)) > 0;) {
        if (!oh) {   /* first block: header check before anything is erased */
            const char *w = br_image_check(s_buf, n, BR_PROJECT_DEF);
            if (w) { snprintf(err, errlen, "%s", w); goto out; }
            if ((e = esp_ota_begin(p, OTA_WITH_SEQUENTIAL_WRITES, &oh)) != ESP_OK) { snprintf(err, errlen, "ota begin 0x%x", e); goto out; }
            g_ldr.app = false;
            e = ESP_FAIL;
        }
        if (g_ldr.done + n > (size ? size : p->size)) { snprintf(err, errlen, "image too long"); goto out; }
        if (esp_ota_write(oh, s_buf, n) != ESP_OK) { snprintf(err, errlen, "flash write"); goto out; }
        psa_hash_update(&hs, s_buf, n);
        g_ldr.done += n;
        if (n < BLK) break;
    }
    if (!oh || (size && g_ldr.done != size)) { snprintf(err, errlen, "interrupted at %lu", (unsigned long)g_ldr.done); goto out; }
    uint8_t got[32]; size_t gl;
    psa_hash_finish(&hs, got, sizeof got, &gl);
    if (sha && memcmp(got, sha, 32)) { e = ESP_ERR_INVALID_CRC; snprintf(err, errlen, "SHA-256 mismatch"); goto out; }
    g_ldr.ph = 'c';
    e = esp_ota_end(oh);   /* esp_image_verify */
    oh = 0;
    if (e != ESP_OK) snprintf(err, errlen, "image verify failed");
    else g_ldr.app = true;
out:
    if (oh) esp_ota_abort(oh);
    psa_hash_abort(&hs);
    return end(e);
}

static esp_err_t put(const esp_partition_t *p, uint32_t off, const uint8_t *d, uint8_t *tmp)
{
    esp_err_t e = esp_partition_write(p, off, d, BLK);
    if (e == ESP_OK) e = esp_partition_read(p, off, tmp, BLK);
    return e != ESP_OK ? e : memcmp(d, tmp, BLK) ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
}

esp_err_t ldr_install_fs(ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen)
{
    const esp_partition_t *p = ldr_fs_part();
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    esp_err_t e = ESP_FAIL;
    begin(size);
    /* an image of another flash size does not mount: refuse it before the erase */
    if (!p || size != p->size) {
        snprintf(err, errlen, "web FS image: %lu B, partition: %lu B", (unsigned long)size, p ? (unsigned long)p->size : 0ul);
        return end(ESP_ERR_INVALID_SIZE);
    }
    uint8_t *head = malloc(3 * BLK), *tmp = head ? head + 2 * BLK : NULL;   /* superblock pair + read-back */
    if (!head) { snprintf(err, errlen, "no memory"); return end(ESP_ERR_NO_MEM); }
    psa_hash_setup(&hs, PSA_ALG_SHA_256);
    if (fill(cb, ctx, head, 2 * BLK) != 2 * BLK) { snprintf(err, errlen, "interrupted at 0"); goto out; }
    if (!ldr_fs_magic(head, head + BLK)) { snprintf(err, errlen, "not a LittleFS image"); goto out; }
    g_ldr.fs = false;
    if ((e = esp_partition_erase_range(p, 0, p->size)) != ESP_OK) { snprintf(err, errlen, "erase 0x%x", e); goto out; }
    psa_hash_update(&hs, head, 2 * BLK);
    g_ldr.done = 2 * BLK;
    for (uint32_t off = 2 * BLK; off < size; off += BLK) {
        if (fill(cb, ctx, s_buf, BLK) != BLK) { e = ESP_FAIL; snprintf(err, errlen, "interrupted at %lu", (unsigned long)off); goto out; }
        if ((e = put(p, off, s_buf, tmp)) != ESP_OK) { snprintf(err, errlen, "flash write 0x%x", e); goto out; }
        psa_hash_update(&hs, s_buf, BLK);
        g_ldr.done = off + BLK;
    }
    uint8_t got[32]; size_t gl;
    psa_hash_finish(&hs, got, sizeof got, &gl);
    if (sha && memcmp(got, sha, 32)) { e = ESP_ERR_INVALID_CRC; snprintf(err, errlen, "SHA-256 mismatch"); goto out; }
    int first = ldr_fs_newer(head, head + BLK);
    e = put(p, first * BLK, head + first * BLK, tmp);
    if (e == ESP_OK) e = put(p, !first * BLK, head + !first * BLK, tmp);
    if (e != ESP_OK) snprintf(err, errlen, "flash write 0x%x", e);
out:
    psa_hash_abort(&hs);
    free(head);
    ldr_fs_ok();
    return end(e);
}

/* app0 holds exactly this image (first `size` bytes) */
bool ldr_app_is(uint32_t size, const uint8_t sha[32])
{
    const esp_partition_t *p = ldr_app_part();
    if (!p || !size || size > p->size) return false;
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    uint8_t got[32]; size_t gl;
    bool ok = psa_hash_setup(&hs, PSA_ALG_SHA_256) == PSA_SUCCESS;
    for (uint32_t off = 0, n; ok && off < size; off += n) {
        n = size - off < BLK ? size - off : BLK;
        ok = esp_partition_read(p, off, s_buf, n) == ESP_OK && psa_hash_update(&hs, s_buf, n) == PSA_SUCCESS;
    }
    ok = ok && psa_hash_finish(&hs, got, sizeof got, &gl) == PSA_SUCCESS && !memcmp(got, sha, 32);
    psa_hash_abort(&hs);
    return ok;
}
