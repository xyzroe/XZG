// LOADER: the only code that writes partitions. Targets are found by label AND subtype (xzg_parts.h); `persist` is never
// opened here. Host test on an emulated flash: test/test_loader_install.c.
#include "loader.h"
#include <string.h>
#include <stdlib.h>
#include "esp_image_format.h"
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

/* install() writes the superblock pair last, so its magic means the image is complete. An FS written by the app or over USB
   passes as well. */
bool ldr_fs_ok(void)
{
    const esp_partition_t *p = ldr_fs_part();
    char m[8];
    bool ok = false;
    for (int b = 0; p && b < 2 && !ok; b++)
        ok = esp_partition_read(p, b * BLK + 8, m, 8) == ESP_OK && !memcmp(m, "littlefs", 8);
    return g_ldr.fs = ok;
}

bool ldr_app_ok(void)
{
    const esp_partition_t *p = ldr_app_part();
    esp_image_metadata_t m;
    if (!p) return g_ldr.app = false;
    const esp_partition_pos_t pos = {.offset = p->address, .size = p->size};
    return g_ldr.app = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &m) == ESP_OK;
}

static int fill(ldr_read_cb cb, void *ctx, uint8_t *b, int want)
{
    int n = 0, k;
    while (n < want && (k = cb(ctx, b + n, want - n)) > 0) n += k;
    return n;
}

static esp_err_t put(const esp_partition_t *p, uint32_t off, const uint8_t *d, uint8_t *tmp)
{
    esp_err_t e = esp_partition_write(p, off, d, BLK);
    if (e == ESP_OK) e = esp_partition_read(p, off, tmp, BLK);
    return e != ESP_OK ? e : memcmp(d, tmp, BLK) ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
}

#define BAD(code, ...) do { e = (code); snprintf(err, errlen, __VA_ARGS__); goto out; } while (0)

/* Both kinds of image: check the head, erase, write the rest with read-back, check the SHA-256, write the head. Without its
   head (first block of an app, superblock pair of the FS) nothing takes the partition for valid, so a cut or a wrong hash
   never leaves something that starts. */
esp_err_t ldr_install(bool fs, ldr_read_cb cb, void *ctx, uint32_t size, const uint8_t *sha, char *err, int errlen)
{
    const esp_partition_t *p = fs ? ldr_fs_part() : ldr_app_part();
    const int head = fs ? 2 * BLK : BLK;
    uint8_t *h = malloc(3 * BLK), *tmp = h ? h + 2 * BLK : NULL, got[32];
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    size_t gl;
    const char *w;
    esp_err_t e;
    g_ldr.failed = false; g_ldr.done = 0; g_ldr.total = size;
    if (g_ldr.ph != 'd') g_ldr.ph = 'w';
    if (!h) BAD(ESP_ERR_NO_MEM, "no memory");
    /* a web FS of another flash size does not mount */
    if (!p || size < BLK || (fs ? size != p->size : size > p->size))
        BAD(ESP_ERR_INVALID_SIZE, "%s has %lu B, space: %lu B", fs ? "web FS image" : "image", (unsigned long)size, p ? (unsigned long)p->size : 0ul);
    psa_hash_setup(&hs, PSA_ALG_SHA_256);
    if (fill(cb, ctx, h, head) != head) BAD(ESP_FAIL, "interrupted at 0");
    if (!fs && (w = br_image_check(h, head, BR_PROJECT_DEF))) BAD(ESP_ERR_INVALID_ARG, "%s", w);
    if (!fs && (w = xzg_app_cores_check(h, head, g_ldr.cores))) BAD(ESP_ERR_INVALID_ARG, "%s", w);
    if (fs && !ldr_fs_magic(h, h + BLK)) BAD(ESP_ERR_INVALID_ARG, "not a LittleFS image");
    if (fs) g_ldr.fs = false; else g_ldr.app = false;
    if ((e = esp_partition_erase_range(p, 0, (size + BLK - 1) / BLK * BLK)) != ESP_OK) BAD(e, "erase 0x%x", e);
    psa_hash_update(&hs, h, head);
    for (uint32_t off = g_ldr.done = head; off < size; off = g_ldr.done) {
        int want = size - off < BLK ? size - off : BLK;
        if (fill(cb, ctx, s_buf, want) != want) BAD(ESP_FAIL, "interrupted at %lu", (unsigned long)off);
        memset(s_buf + want, 0xFF, BLK - want);
        if ((e = put(p, off, s_buf, tmp)) != ESP_OK) BAD(e, "flash write 0x%x", e);
        psa_hash_update(&hs, s_buf, want);
        g_ldr.done = off + want;
    }
    psa_hash_finish(&hs, got, sizeof got, &gl);
    if (sha && memcmp(got, sha, 32)) BAD(ESP_ERR_INVALID_CRC, "SHA-256 mismatch");
    g_ldr.ph = 'c';
    int first = fs && ldr_fs_newer(h, h + BLK);
    e = put(p, first * BLK, h + first * BLK, tmp);
    if (e == ESP_OK && fs) e = put(p, !first * BLK, h + !first * BLK, tmp);
    if (e != ESP_OK) BAD(e, "flash write 0x%x", e);
    if (!fs && !ldr_app_ok()) {
        esp_partition_erase_range(p, 0, BLK);
        BAD(ESP_ERR_INVALID_RESPONSE, "image verify failed");
    }
out:
    psa_hash_abort(&hs);
    free(h);
    ldr_fs_ok();
    g_ldr.failed = e != ESP_OK;
    g_ldr.ph = e == ESP_OK ? 'o' : 0;
    return e;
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
