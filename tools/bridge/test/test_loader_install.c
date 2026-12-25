// loader_install.c on an emulated flash with our three partition tables: installs write app0 or littlefs and nothing else
#include "loader.h"
#include "esp_image_format.h"
#include "loader_logic.h"
#include "manifest.h"
#include <assert.h>
#include <stdlib.h>
#include <openssl/sha.h>

struct ldr_status g_ldr;
static uint8_t *F;                /* flash */
static uint32_t FS;
static esp_partition_t P[9];
static int nP;
static long wr_left = -1;         /* >= 0: power cut after that many 4 KB writes */
static int first_sb = -1;         /* superblock written first */

static void add(int t, int s, uint32_t a, uint32_t n, const char *l) { P[nP] = (esp_partition_t){.type = t, .subtype = s, .address = a, .size = n}; strcpy(P[nP++].label, l); }
const esp_partition_t *esp_partition_find_first(int t, int s, const char *l)
{
    for (int i = 0; i < nP; i++) if (P[i].type == t && P[i].subtype == s && (!l || !strcmp(l, P[i].label))) return &P[i];
    return NULL;
}
static int in(const esp_partition_t *p, size_t o, size_t n) { return o <= p->size && n <= p->size - o; }
esp_err_t esp_partition_read(const esp_partition_t *p, size_t o, void *d, size_t n) { assert(in(p, o, n)); memcpy(d, F + p->address + o, n); return 0; }
esp_err_t esp_partition_write(const esp_partition_t *p, size_t o, const void *s, size_t n)
{
    assert(in(p, o, n));
    if (!wr_left) return ESP_FAIL;
    if (wr_left > 0) wr_left--;
    if (p->subtype == XZG_SUB_WEBFS && o < 8192 && first_sb < 0) first_sb = o / 4096;
    for (size_t i = 0; i < n; i++) F[p->address + o + i] &= ((const uint8_t *)s)[i];   /* NOR: only 1 -> 0 */
    return 0;
}
esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t o, size_t n) { assert(in(p, o, n) && o % 4096 == 0 && n % 4096 == 0); memset(F + p->address + o, 0xFF, n); return 0; }
static int img_bad;   /* the image's own hash is wrong */
esp_err_t esp_image_verify(int mode, const esp_partition_pos_t *pos, esp_image_metadata_t *m) { (void)mode; (void)m; return img_bad || F[pos->offset] != 0xE9 ? ESP_FAIL : ESP_OK; }

struct src { const uint8_t *d; uint32_t n, at, cut; };
static int rd(void *c, uint8_t *b, int max)   /* odd chunks, optional cut */
{
    struct src *s = c;
    uint32_t end = s->cut ? s->cut : s->n, k = end - s->at;
    if (!k) return s->cut ? -1 : 0;
    if (k > 1461) k = 1461;
    if (k > (uint32_t)max) k = max;
    memcpy(b, s->d + s->at, k); s->at += k;
    return k;
}
/* SHA-256 over everything except one partition */
static void rest(const char *but, uint8_t out[32])
{
    const esp_partition_t *p = NULL;
    for (int i = 0; i < nP; i++) if (!strcmp(P[i].label, but)) p = &P[i];
    SHA256_CTX c; SHA256_Init(&c);
    SHA256_Update(&c, F, p->address);
    SHA256_Update(&c, F + p->address + p->size, FS - p->address - p->size);
    SHA256_Final(out, &c);
}

static void layout(const xzg_layout_t *l, int swap)
{
    uint8_t a[32], b[32], sha[32], bad[32];
    char err[80];
    FS = (uint32_t)l->flash_mb << 20;
    F = realloc(F, FS);
    for (uint32_t i = 0; i < FS; i++) F[i] = (uint8_t)(rand() >> 7);
    nP = 0;
    /* `swap`: a foreign 0x83 partition in front of ours, as `persist` would be if it had that subtype */
    add(0, 0x10, XZG_APP_OFF, l->app_size, "app0");
    add(0, 0, l->loader_off, XZG_LOADER_SIZE, "loader");
    add(1, swap ? 0x83 : XZG_SUB_PERSIST, l->persist_off, l->persist_size, "persist");
    add(1, 0x83, l->webfs_off, l->webfs_size, "littlefs");
    add(1, 0x40, l->certs_off, XZG_CERTS_SIZE, "certs");
    memcpy(F + l->persist_off + 8, "littlefs", 8);
    assert(!strcmp(ldr_fs_part()->label, "littlefs") && ldr_fs_part()->address == l->webfs_off);
    assert(ldr_layout(ldr_app_part()->size) == l);
    memset(&g_ldr, 0, sizeof g_ldr);
    g_ldr.cores = 2;
    assert(!ldr_fs_ok());          /* the magic in persist does not count */

    /* web FS */
    uint8_t *im = malloc(l->app_size + 4096);
    for (uint32_t i = 0; i < l->app_size + 4096; i++) im[i] = (uint8_t)(rand() >> 7);
    memcpy(im + 8, "littlefs", 8); memcpy(im + 4096 + 8, "littlefs", 8);
    memset(im, 0, 4); memset(im + 4096, 0, 4); im[0] = 1; im[4096] = 2;   /* block 1 is newer */
    uint32_t n = l->webfs_size;
    SHA256(im, n, sha); memcpy(bad, sha, 32); bad[31] ^= 1;
    rest("littlefs", a);
    first_sb = -1;
    struct src s = {im, n, 0, 0};
    assert(ldr_install(true, rd, &s, n, sha, err, sizeof err) == ESP_OK && g_ldr.fs && !g_ldr.failed && g_ldr.done == n);
    assert(!memcmp(F + l->webfs_off, im, n) && first_sb == 1);
    rest("littlefs", b); assert(!memcmp(a, b, 32));
    /* refused before the erase: other size, no LittleFS */
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(true, rd, &s, n - 4096, NULL, err, sizeof err) == ESP_ERR_INVALID_SIZE && g_ldr.fs);
    s = (struct src){im + 16384, n, 0, 0};
    assert(ldr_install(true, rd, &s, n, NULL, err, sizeof err) != ESP_OK && ldr_fs_ok() && !memcmp(F + l->webfs_off, im, n));
    /* wrong hash, cut download, power cut: never "complete" */
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(true, rd, &s, n, bad, err, sizeof err) == ESP_ERR_INVALID_CRC && !g_ldr.fs && !strcmp(err, "SHA-256 mismatch"));
    s = (struct src){im, n, 0, n - 100};
    assert(ldr_install(true, rd, &s, n, sha, err, sizeof err) != ESP_OK && !g_ldr.fs && g_ldr.failed);
    long blocks = n / 4096;
    for (long c = 0; c < blocks; c += 7) {
        wr_left = c; s = (struct src){im, n, 0, 0};
        assert(ldr_install(true, rd, &s, n, sha, err, sizeof err) != ESP_OK && ldr_fs_ok() == (c >= blocks - 1));
    }
    wr_left = -1;
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(true, rd, &s, n, sha, err, sizeof err) == ESP_OK && g_ldr.fs);
    rest("littlefs", b); assert(!memcmp(a, b, 32));   /* persist and the others untouched by all of this */

    /* app */
    memset(im, 0, 112); im[0] = 0xE9; im[1] = 5; im[12] = BR_CHIP_ID;
    im[32] = 0x32; im[33] = 0x54; im[34] = 0xCD; im[35] = 0xAB; strcpy((char *)im + 80, BR_PROJECT_DEF);
    n = l->app_size - 1000;
    SHA256(im, n, sha);
    rest("app0", a);
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) == ESP_OK && g_ldr.app);
    assert(ldr_app_is(n, sha) && !ldr_app_is(n, bad) && !ldr_app_is(n - 1, sha) && !ldr_app_is(0, sha));
    im[12] ^= 9;   /* other chip: refused, installed app untouched */
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(false, rd, &s, n, NULL, err, sizeof err) != ESP_OK && g_ldr.app && strstr(err, "another chip") && ldr_app_is(n, sha));
    im[12] ^= 9;
    s = (struct src){im, l->app_size + 1, 0, 0};
    assert(ldr_install(false, rd, &s, l->app_size + 1, NULL, err, sizeof err) == ESP_ERR_INVALID_SIZE && ldr_app_is(n, sha));
    s = (struct src){im, n, 0, 0};   /* size unknown */
    assert(ldr_install(false, rd, &s, 0, NULL, err, sizeof err) == ESP_ERR_INVALID_SIZE && ldr_app_is(n, sha));
    s = (struct src){im, n, 0, 0};   /* the image is fine, but not the one we were promised: must not start */
    assert(ldr_install(false, rd, &s, n, bad, err, sizeof err) == ESP_ERR_INVALID_CRC && !g_ldr.app && !ldr_app_ok());
    s = (struct src){im, n, 0, 0}; img_bad = 1;
    assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) != ESP_OK); img_bad = 0;
    assert(!ldr_app_ok());
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) == ESP_OK && ldr_app_is(n, sha));
    /* built for another number of cores: refused before the erase, for a download as for an upload (no hash) */
    static const struct { int chip, img; bool ok; } CO[] = {{1, 0, 0}, {1, 1, 1}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}, {2, 2, 1}};
    for (int k = 0; k < 6; k++) {
        const xzg_cores_desc_t d = {.magic = CO[k].img ? XZG_CORES_MAGIC : 0, .cores = CO[k].img};
        uint8_t keep[sizeof d], h2[32];
        memcpy(keep, im + XZG_CORES_OFF, sizeof d); memcpy(im + XZG_CORES_OFF, &d, sizeof d);
        SHA256(im, n, h2);
        g_ldr.cores = CO[k].chip;
        s = (struct src){im, n, 0, 0};
        esp_err_t e = ldr_install(false, rd, &s, n, k & 1 ? h2 : NULL, err, sizeof err);
        assert(CO[k].ok ? e == ESP_OK && ldr_app_is(n, h2) : e == ESP_ERR_INVALID_ARG && ldr_app_is(n, sha) && strstr(err, "-solo"));
        memcpy(im + XZG_CORES_OFF, keep, sizeof d);
        g_ldr.cores = 2; s = (struct src){im, n, 0, 0};
        assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) == ESP_OK);
    }
    for (long c = 0; c < (long)(n / 4096); c += 61) {   /* power cut: the first block is written last */
        wr_left = c; s = (struct src){im, n, 0, 0};
        assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) != ESP_OK && !ldr_app_ok());
    }
    wr_left = -1;
    s = (struct src){im, n, 0, 0};
    assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) == ESP_OK && ldr_app_is(n, sha));
    s = (struct src){im, n, 0, 5000};
    assert(ldr_install(false, rd, &s, n, sha, err, sizeof err) == ESP_FAIL && !g_ldr.app && !ldr_app_ok());
    rest("app0", b); assert(!memcmp(a, b, 32));
    free(im);
}

int main(void)
{
    for (int sw = 0; sw < 2; sw++)
        for (unsigned i = 0; i < 3; i++) layout(&XZG_LAYOUTS[i], sw);
    assert(ldr_claim() && !ldr_claim()); ldr_release(); assert(ldr_claim());
    free(F);
    printf("test_loader_install: OK (chip %d)\n", BR_CHIP_ID);
    return 0;
}
