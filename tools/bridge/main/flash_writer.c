// Flash writer, see flash_writer.h and README "Finisher".
#include "flash_writer.h"
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_rom_md5.h"
#include "esp_rom_spiflash.h"
#include "esp_rom_sys.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
#include "esp_private/cache_utils.h"
#include "hal/wdt_hal.h"
#include "soc/timer_group_struct.h"
#include "psa/crypto.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "fw";
#define SEC FP_SECTOR

static uint8_t s_buf[SEC];   /* staging / read-back buffer (task context only) */
static uint8_t s_rb[SEC];

static esp_err_t write_verify(uint32_t addr, const uint8_t *data, size_t len)
{
    esp_err_t e = esp_flash_write(NULL, data, addr, len);
    if (e == ESP_OK) e = esp_flash_read(NULL, s_rb, addr, len);
    if (e == ESP_OK && memcmp(s_rb, data, len)) e = ESP_ERR_INVALID_CRC;
    return e;
}

esp_err_t fw_precheck(uint32_t *slot, uint32_t *bsize)
{
    uint32_t fsz = 0;
    if (esp_flash_get_size(NULL, &fsz) != ESP_OK || fsz != FP_FLASH_SIZE) return ESP_ERR_INVALID_SIZE;
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (!run || (run->address != FP_LEG_APP0 && run->address != FP_LEG_APP1)) return ESP_ERR_NOT_SUPPORTED;
    esp_partition_pos_t pos = {.offset = run->address, .size = run->size};
    esp_image_metadata_t md;
    if (esp_image_get_metadata(&pos, &md) != ESP_OK) return ESP_FAIL;
    uint8_t *t = s_buf;
    if (esp_flash_read(NULL, t, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return ESP_FAIL;
    if (fp_table_classify(t, FP_TABLE_LEN) != FP_TABLE_LEGACY_A) return ESP_ERR_INVALID_STATE;
    /* MD5 entry after 6 entries: 0xEBEB + 14 x 0xFF + md5(entries) */
    md5_context_t c; uint8_t d[16];
    esp_rom_md5_init(&c); esp_rom_md5_update(&c, t, 6 * 32); esp_rom_md5_final(d, &c);
    if (memcmp(d, t + 6 * 32 + 16, 16)) return ESP_ERR_INVALID_CRC;
    *slot = run->address;
    *bsize = md.image_len;
    return ESP_OK;
}

esp_err_t fw_journal_read(struct fp_jrec *last, int *next)
{
    if (esp_flash_read(NULL, s_buf, FP_JOURNAL, SEC) != ESP_OK) return ESP_FAIL;
    int n = fp_journal_scan(s_buf, last);
    if (next) *next = n;
    return ESP_OK;
}

esp_err_t fw_journal_append(const struct fp_jrec *r)
{
    struct fp_jrec last; int n;
    if (fw_journal_read(&last, &n) != ESP_OK) return ESP_FAIL;
    if (n > (int)(SEC / FP_JREC_SIZE) - 8) {   /* keep >= 8 free slots for the finisher; compact */
        if (esp_flash_erase_region(NULL, FP_JOURNAL, SEC) != ESP_OK) return ESP_FAIL;
        n = 0;
    }
    uint8_t rec[FP_JREC_SIZE];
    fp_jrec_encode(r, rec);
    return write_verify(FP_JOURNAL + n * FP_JREC_SIZE, rec, FP_JREC_SIZE);
}

/* write one image sector-chunk; erase the target sector when we enter it */
static esp_err_t put(const struct fp_plan *p, uint32_t off, const uint8_t *d, size_t n)
{
    while (n) {
        uint32_t a = fp_stage_addr(p, off);
        if (!a) return ESP_ERR_INVALID_SIZE;
        size_t room = SEC - (a % SEC);
        /* do not cross a plan range boundary in one write */
        size_t k = n < room ? n : room;
        for (size_t i = 1; i < k; i++) if (fp_stage_addr(p, off + i) != a + i) { k = i; break; }
        if (a % SEC == 0 && esp_flash_erase_region(NULL, a, SEC) != ESP_OK) return ESP_FAIL;
        esp_err_t e = write_verify(a, d, k);
        if (e != ESP_OK) return e;
        off += k; d += k; n -= k;
    }
    return ESP_OK;
}

esp_err_t fw_staged_crc(const struct fp_plan *p, uint32_t *out)
{
    uint32_t crc = 0;
    for (uint32_t off = 0; off < p->image_size;) {
        uint32_t a = fp_stage_addr(p, off), k = SEC - (a % SEC);
        if (k > p->image_size - off) k = p->image_size - off;
        for (uint32_t i = 1; i < k; i++) if (fp_stage_addr(p, off + i) != a + i) { k = i; break; }
        if (esp_flash_read(NULL, s_rb, a, k) != ESP_OK) return ESP_FAIL;
        crc = esp_rom_crc32_le(crc, s_rb, k);
        off += k;
    }
    *out = crc;
    return ESP_OK;
}

esp_err_t fw_stage(const struct fp_plan *p, fw_read_cb cb, void *ctx, const uint8_t expect_sha[32], uint32_t *out_crc)
{
    psa_crypto_init();
    psa_hash_operation_t h = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&h, PSA_ALG_SHA_256) != PSA_SUCCESS) return ESP_FAIL;
    uint32_t off = 0;
    esp_err_t e = ESP_OK;
    while (e == ESP_OK) {
        int n = cb(ctx, s_buf, SEC);
        if (n < 0) { e = ESP_FAIL; break; }
        if (n == 0) break;
        if (off + (uint32_t)n > p->image_size) { e = ESP_ERR_INVALID_SIZE; break; }
        if (off == 0 && s_buf[0] != ESP_IMAGE_HEADER_MAGIC) { e = ESP_ERR_INVALID_VERSION; break; }
        psa_hash_update(&h, s_buf, n);
        e = put(p, off, s_buf, n);
        off += n;
    }
    uint8_t sha[32]; size_t sl = 0;
    psa_status_t ps = psa_hash_finish(&h, sha, sizeof sha, &sl);
    if (e != ESP_OK) return e;
    if (off != p->image_size || ps != PSA_SUCCESS) return ESP_ERR_INVALID_SIZE;
    if (expect_sha && memcmp(sha, expect_sha, 32)) return ESP_ERR_INVALID_CRC;
    return fw_staged_crc(p, out_crc);
}

static esp_err_t sha_region(uint32_t addr, uint32_t len, uint8_t out[32])
{
    psa_crypto_init();
    psa_hash_operation_t h = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&h, PSA_ALG_SHA_256) != PSA_SUCCESS) return ESP_FAIL;
    esp_err_t e = ESP_OK;
    for (uint32_t o = 0; o < len && e == ESP_OK; o += SEC) {
        e = esp_flash_read(NULL, s_rb, addr + o, SEC);
        if (e == ESP_OK) psa_hash_update(&h, s_rb, SEC);
    }
    size_t sl = 0;
    if (psa_hash_finish(&h, out, 32, &sl) != PSA_SUCCESS && e == ESP_OK) e = ESP_FAIL;
    return e;
}

esp_err_t fw_selfcopy_check(const struct fp_plan *p, bool *equal)
{
    uint8_t a[32], b[32];
    *equal = false;
    if (!p->self_copy || !p->bridge_extent || p->bridge_extent > FP_LEG_SLOT_SIZE) return ESP_ERR_INVALID_ARG;
    esp_err_t e = sha_region(p->orig_slot, p->bridge_extent, a);
    if (e == ESP_OK) e = sha_region(FP_LEG_APP0, p->bridge_extent, b);
    if (e == ESP_OK) *equal = !memcmp(a, b, 32);
    return e;
}

esp_err_t fw_selfcopy_to_app0(const struct fp_plan *p)
{
    bool eq = false;
    esp_err_t e = fw_selfcopy_check(p, &eq);
    if (e != ESP_OK) return e;
    if (eq) { ESP_LOGI(TAG, "self-copy: app0 already holds the bridge (%lu B)", (unsigned long)p->bridge_extent); return ESP_OK; }
    uint32_t len = p->bridge_extent;
    printf("fw: self-copy: 0x%lx -> 0x%x, %lu B (legacy app0 is overwritten now)\n", (unsigned long)p->orig_slot, FP_LEG_APP0, (unsigned long)len);
    for (uint32_t o = 0; o < len; o += SEC) {
        if (esp_flash_read(NULL, s_buf, p->orig_slot + o, SEC) != ESP_OK) return ESP_FAIL;
        if ((e = esp_flash_erase_region(NULL, FP_LEG_APP0 + o, SEC)) != ESP_OK) return e;
        if ((e = write_verify(FP_LEG_APP0 + o, s_buf, SEC)) != ESP_OK) return e;
        if (o % 0x40000 == 0) ESP_LOGI(TAG, "self-copy: %lu / %lu KB", (unsigned long)(o >> 10), (unsigned long)(len >> 10));
        if (o % 0x10000 == 0) vTaskDelay(1);   /* let the web server / idle task run */
    }
    if ((e = fw_selfcopy_check(p, &eq)) != ESP_OK) return e;
    ESP_LOGI(TAG, "self-copy: SHA-256 %s", eq ? "equal" : "MISMATCH");
    return eq ? ESP_OK : ESP_ERR_INVALID_CRC;
}

esp_err_t fw_otadata_select(int slot, uint32_t state)
{
    uint8_t c0[32], c1[32], o0[32], o1[32]; int ni;
    if (esp_flash_read(NULL, c0, FP_OTADATA_ADDR, 32) != ESP_OK || esp_flash_read(NULL, c1, FP_OTADATA_ADDR + SEC, 32) != ESP_OK)
        return ESP_FAIL;
    if (fp_ota_build(c0, c1, slot, state, o0, o1, &ni) != FP_OK) return ESP_ERR_INVALID_ARG;
    /* new entry first (into the inactive sector), then rewrite the other only if it changed */
    const uint8_t *w[2] = {o0, o1}, *c[2] = {c0, c1};
    for (int k = 0; k < 2; k++) {
        int i = k ? !ni : ni;
        if (k && !memcmp(w[i], c[i], 32)) continue;
        uint32_t a = FP_OTADATA_ADDR + i * SEC;
        if (esp_flash_erase_region(NULL, a, SEC) != ESP_OK) return ESP_FAIL;
        esp_err_t e = write_verify(a, w[i], 32);
        if (e != ESP_OK) return e;
    }
    return ESP_OK;
}

esp_err_t fw_table_write(const uint8_t tbl[FP_TABLE_LEN])
{
    static uint8_t old[FP_TABLE_LEN];
    if (esp_flash_read(NULL, old, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return ESP_FAIL;
    for (int r = 0; r < 3; r++) {
        if (esp_flash_erase_region(NULL, FP_TABLE_ADDR, SEC) == ESP_OK && write_verify(FP_TABLE_ADDR, tbl, FP_TABLE_LEN) == ESP_OK)
            return ESP_OK;
    }
    esp_flash_erase_region(NULL, FP_TABLE_ADDR, SEC);
    write_verify(FP_TABLE_ADDR, old, FP_TABLE_LEN);
    return ESP_ERR_INVALID_CRC;
}

esp_err_t fw_bootloader_check(const uint8_t *bl, size_t len)
{
    if (len < sizeof(esp_image_header_t) || len > FP_BOOT_MAX) return ESP_ERR_INVALID_SIZE;
    const esp_image_header_t *h = (const esp_image_header_t *)bl;
    if (h->magic != ESP_IMAGE_HEADER_MAGIC) return ESP_ERR_INVALID_VERSION;
    if (h->chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID) return ESP_ERR_NOT_SUPPORTED;
    return ESP_OK;
}

esp_err_t fw_bootloader_write(const uint8_t *bl, size_t len)
{
    esp_err_t e = fw_bootloader_check(bl, len);
    if (e != ESP_OK) return e;
    for (int r = 0; r < 3; r++) {
        if (esp_flash_erase_region(NULL, FP_BOOT_ADDR, FP_BOOT_MAX) != ESP_OK) continue;
        size_t off = 0;
        for (e = ESP_OK; e == ESP_OK && off < len; off += SEC) {
            size_t k = len - off < SEC ? len - off : SEC;
            e = write_verify(FP_BOOT_ADDR + off, bl + off, k);
        }
        if (e == ESP_OK) return ESP_OK;
    }
    return ESP_ERR_INVALID_CRC;
}

/* ================= finisher: IRAM code, DRAM data, no logging, ROM flash API only ================= */
/* Zero-initialised finisher buffers are plain .bss: .bss always lives in internal DRAM (never flash or PSRAM),
 * so it stays reachable with the cache off. DRAM_ATTR would put them into .dram1 (= .data) and store 70+ KB of
 * zeros in the image. Only f_wdt (non-zero initialiser) keeps DRAM_ATTR. */
#define FIN_TBL_MAX FP_TABLE_LEN
static uint32_t f_buf[SEC / 4];
static uint32_t f_rb[SEC / 4];
static uint32_t f_tbl_new[FP_TABLE_LEN / 4], f_tbl_old[FP_TABLE_LEN / 4];
static uint32_t f_bl_new[FP_BOOT_MAX / 4], f_bl_old[FP_BOOT_MAX / 4];
static uint32_t f_ota[2][8];          /* new otadata entries (sector 0 / 1) */
static uint32_t f_jrec[4][FP_JREC_SIZE / 4];
static struct {
    uint32_t ov_src, ov_dst, ov_len, ov_crc;    /* overlap copy scratch -> dest */
    uint32_t bl_len, ota_first, ota_write_other, j_addr, j_n;
    int from;
} f;

/* Watchdogs. With caches + interrupts off for seconds (0x96000 B overlap = 150 sectors, see README) nothing can feed
   the interrupt WDT (TG1 MWDT, 300 ms, fed from the tick ISR), the task WDT (TG0 MWDT) or the RTC WDT (left armed by the
   bootloader, CONFIG_BOOTLOADER_WDT_TIME_MS). First hardware run: TG1WDT_SYS_RESET right after "caches off now".
   Choice: DISABLE all three before the finisher (feeding alone needs a per-sector bound we cannot guarantee: one ROM erase
   can take up to ~400 ms > 300 ms int-WDT), and additionally feed between overlap chunks (harmless when disabled, and a
   safety net should anything re-arm them). wdt_hal_* are in wdt_hal_iram.o, placed in IRAM by esp_hal_wdt/linker.lf
   (noflash; verified with the map file). The contexts are DRAM data built here, no flash-resident wdt_hal_init.
   Success path never re-enables (ROM software reset at the end). Failure path: fw_finish re-enables the MWDTs that were
   running before (RTC WDT stays off, the bridge loop does not feed it). */
static DRAM_ATTR wdt_hal_context_t f_wdt[3] = {
    {.inst = WDT_MWDT0, .mwdt_dev = &TIMERG0},
    {.inst = WDT_MWDT1, .mwdt_dev = &TIMERG1},
    RWDT_HAL_CONTEXT_DEFAULT(),
};
static bool f_wdt_was_on[3];
#define FIN_CHUNK_SECTORS 16   /* overlap copy: feed the WDTs at least every 64 KB */

static IRAM_ATTR void f_wdt_feed(void)
{
    for (int i = 0; i < 3; i++) {
        wdt_hal_write_protect_disable(&f_wdt[i]);
        wdt_hal_feed(&f_wdt[i]);
        wdt_hal_write_protect_enable(&f_wdt[i]);
    }
}

static IRAM_ATTR void f_wdt_off(void)
{
    for (int i = 0; i < 3; i++) {
        f_wdt_was_on[i] = wdt_hal_is_enabled(&f_wdt[i]);
        wdt_hal_write_protect_disable(&f_wdt[i]);
        wdt_hal_feed(&f_wdt[i]);
        wdt_hal_disable(&f_wdt[i]);
        wdt_hal_write_protect_enable(&f_wdt[i]);
    }
}

static void f_wdt_restore_mwdt(void)   /* failure path only, task context, caches on */
{
    for (int i = 0; i < 2; i++) {
        if (!f_wdt_was_on[i]) continue;
        wdt_hal_write_protect_disable(&f_wdt[i]);
        wdt_hal_feed(&f_wdt[i]);
        wdt_hal_enable(&f_wdt[i]);
        wdt_hal_write_protect_enable(&f_wdt[i]);
    }
}

static IRAM_ATTR int f_erase(uint32_t addr, uint32_t len)
{
    for (uint32_t a = addr; a < addr + len; a += SEC)
        if (esp_rom_spiflash_erase_sector(a / SEC) != ESP_ROM_SPIFLASH_RESULT_OK) return -1;
    return 0;
}

static IRAM_ATTR int f_write_verify(uint32_t addr, const uint32_t *src, uint32_t len)
{
    for (uint32_t o = 0; o < len; o += SEC) {
        uint32_t k = len - o < SEC ? len - o : SEC;
        k = (k + 3) & ~3u;
        if (esp_rom_spiflash_write(addr + o, src + o / 4, k) != ESP_ROM_SPIFLASH_RESULT_OK) return -1;
        if (esp_rom_spiflash_read(addr + o, f_rb, k) != ESP_ROM_SPIFLASH_RESULT_OK) return -1;
        const uint32_t *s = src + o / 4;
        for (uint32_t i = 0; i < k / 4; i++) if (f_rb[i] != s[i]) return -1;
    }
    return 0;
}

static IRAM_ATTR void f_journal(int i)   /* append record i at the next free journal slot (no gaps) */
{
    esp_rom_spiflash_write(f.j_addr + f.j_n * FP_JREC_SIZE, f_jrec[i], FP_JREC_SIZE);
    f.j_n++;
}

static IRAM_ATTR int f_region(uint32_t addr, const uint32_t *data, uint32_t len, uint32_t region, const uint32_t *restore)
{
    for (int r = 0; r < 3; r++)
        if (f_erase(addr, region) == 0 && f_write_verify(addr, data, len) == 0) return 0;
    if (restore) { f_erase(addr, region); f_write_verify(addr, restore, len); }
    return -1;
}

/* returns 0 (never: resets) or a negative step code */
static IRAM_ATTR __attribute__((noinline)) int finisher(void)
{
    if (f.from < FP_ST_COPIED) {
        if (f.ov_len) {
            uint32_t crc = 0;
            for (uint32_t o = 0, n = 0; o < f.ov_len; o += SEC, n++) {
                if (n % FIN_CHUNK_SECTORS == 0) f_wdt_feed();
                uint32_t k = f.ov_len - o < SEC ? f.ov_len - o : SEC;
                if (esp_rom_spiflash_read(f.ov_src + o, f_buf, SEC) != ESP_ROM_SPIFLASH_RESULT_OK) return -1;
                if (f_erase(f.ov_dst + o, SEC) || f_write_verify(f.ov_dst + o, f_buf, (k + 3) & ~3u)) return -1;
                crc = esp_rom_crc32_le(crc, (const uint8_t *)f_buf, k);
            }
            if (crc != f.ov_crc) return -2;
        }
        f_journal(0);
    }
    f_wdt_feed();
    if (f.from < FP_ST_TABLE) {
        if (f_region(FP_TABLE_ADDR, f_tbl_new, FP_TABLE_LEN, SEC, f_tbl_old)) return -3;
        f_journal(1);
    }
    f_wdt_feed();
    if (f.from < FP_ST_BOOTLOADER) {
        if (f_region(FP_BOOT_ADDR, f_bl_new, f.bl_len, FP_BOOT_MAX, f_bl_old)) return -4;
        f_journal(2);
    }
    /* otadata: new entry into the inactive sector first, then the other (only if it changed) */
    uint32_t a = FP_OTADATA_ADDR + f.ota_first * SEC;
    if (f_region(a, f_ota[f.ota_first], 32, SEC, NULL)) return -5;
    if (f.ota_write_other) {
        a = FP_OTADATA_ADDR + (!f.ota_first) * SEC;
        if (f_region(a, f_ota[!f.ota_first], 32, SEC, NULL)) return -6;
    }
    f_journal(3);
    esp_rom_software_reset_system();
    return 0;
}

/* The whole caches-off window lives in IRAM: no instruction after the cache disable may be fetched from flash
   (before this, fw_finish (flash) itself continued after the disable call). */
static IRAM_ATTR __attribute__((noinline)) int finisher_run(void)
{
    spi_flash_disable_interrupts_caches_and_other_cpu();
    f_wdt_off();
    int rc = finisher();
    spi_flash_enable_interrupts_caches_and_other_cpu();
    return rc;
}

esp_err_t fw_finish(const struct fp_plan *p, enum fp_state from, uint32_t staged_crc, const uint8_t *new_table,
                    const uint8_t *bl, size_t bl_len)
{
    if (fw_bootloader_check(bl, bl_len) != ESP_OK) return ESP_ERR_INVALID_VERSION;
    if (fp_table_classify(new_table, FP_TABLE_LEN) != FP_TABLE_TARGET) return ESP_ERR_INVALID_ARG;
    /* everything the finisher needs is prepared here, in task context */
    memset(&f, 0, sizeof f);
    f.from = from;
    uint32_t ov_crc = 0;
    if (p->n_staged) {
        f.ov_src = p->staged[0].flash_addr;
        f.ov_dst = FP_DEST + p->staged[0].img_off;
        f.ov_len = p->staged[0].len;
        for (uint32_t o = 0; o < f.ov_len; o += SEC) {   /* CRC of the scratch copy = what dest must contain */
            uint32_t k = f.ov_len - o < SEC ? f.ov_len - o : SEC;
            if (esp_flash_read(NULL, s_rb, f.ov_src + o, k) != ESP_OK) return ESP_FAIL;
            ov_crc = esp_rom_crc32_le(ov_crc, s_rb, k);
        }
        f.ov_crc = ov_crc;
    }
    uint32_t all;
    if (fw_staged_crc(p, &all) != ESP_OK || all != staged_crc) return ESP_ERR_INVALID_CRC;
    memcpy(f_tbl_new, new_table, FP_TABLE_LEN);
    if (esp_flash_read(NULL, f_tbl_old, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return ESP_FAIL;
    memset(f_bl_new, 0xFF, sizeof f_bl_new);
    memcpy(f_bl_new, bl, bl_len);
    f.bl_len = (bl_len + 3) & ~3u;
    if (esp_flash_read(NULL, f_bl_old, FP_BOOT_ADDR, FP_BOOT_MAX) != ESP_OK) return ESP_FAIL;
    if (fw_bootloader_check((const uint8_t *)f_bl_old, FP_BOOT_MAX) == ESP_ERR_NOT_SUPPORTED) return ESP_ERR_NOT_SUPPORTED;
    /* otadata for the TARGET table: app1 (ota_1) = slot 1, state NEW (rollback bootloader verifies first boot) */
    uint8_t c0[32], c1[32]; int ni;
    if (esp_flash_read(NULL, c0, FP_OTADATA_ADDR, 32) != ESP_OK || esp_flash_read(NULL, c1, FP_OTADATA_ADDR + SEC, 32) != ESP_OK)
        return ESP_FAIL;
    if (fp_ota_build(c0, c1, 1, FP_OTA_IMG_NEW, (uint8_t *)f_ota[0], (uint8_t *)f_ota[1], &ni) != FP_OK) return ESP_FAIL;
    f.ota_first = ni;
    f.ota_write_other = memcmp(f_ota[!ni], ni ? c0 : c1, 32) != 0;
    /* journal records (finisher only appends: needs 4 free slots) */
    struct fp_jrec last; int next;
    if (fw_journal_read(&last, &next) != ESP_OK) return ESP_FAIL;
    if (next > (int)(SEC / FP_JREC_SIZE) - 4) {
        if (esp_flash_erase_region(NULL, FP_JOURNAL, SEC) != ESP_OK) return ESP_FAIL;
        next = 0;
    }
    f.j_addr = FP_JOURNAL + next * FP_JREC_SIZE;
    const enum fp_state js[4] = {FP_ST_COPIED, FP_ST_TABLE, FP_ST_BOOTLOADER, FP_ST_DONE};
    for (int i = 0; i < 4; i++) {
        struct fp_jrec r = {.state = js[i], .seq = last.seq + 1 + i, .running_slot = p->orig_slot,
                            .image_size = p->image_size, .staged_crc = staged_crc};
        fp_jrec_encode(&r, (uint8_t *)f_jrec[i]);
    }
    printf("fw: finisher: overlap 0x%lx B, bootloader %u B, otadata sector %d; caches off now\n",
             (unsigned long)f.ov_len, (unsigned)bl_len, ni);
    fflush(stdout);   /* printed before the caches go off */
    int rc = finisher_run();
    f_wdt_restore_mwdt();
    printf("fw: finisher failed at step %d\n", rc);
    return ESP_FAIL;
}
