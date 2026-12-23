// Flash writer, see flash_writer.h and README "Finisher".
#include "flash_writer.h"
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_flash.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_md5.h"
#include "esp_rom_spiflash.h"
#include "esp_rom_sys.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
#include "esp_flash_chips/esp_flash_types.h"
#include "esp_private/cache_utils.h"
#include "hal/wdt_hal.h"
#include "soc/timer_group_struct.h"
#include "psa/crypto.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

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

/* ---- flash size ---- */
/* The driver refuses everything above the size in the image header (4 MB for the bridge and for every legacy image). */
static void limit_mb(uint32_t mb) { if (esp_flash_default_chip->size < mb << 20) esp_flash_default_chip->size = mb << 20; }

/* 1 = the table sector shows up again at +off: the chip ignores that address bit */
static int alias_at(uint32_t off)
{
    if (esp_flash_read(NULL, s_buf, FP_TABLE_ADDR, SEC) != ESP_OK || esp_flash_read(NULL, s_rb, FP_TABLE_ADDR + off, SEC) != ESP_OK) return 1;
    return !memcmp(s_buf, s_rb, SEC);
}

const xzg_layout_t *fw_layout(uint32_t want_mb, uint32_t *phys)
{
    uint32_t n = 0;
    if (esp_flash_get_physical_size(NULL, &n) != ESP_OK) n = 0;
    if (phys) *phys = n;
    if (want_mb) {   /* decided before, only lift the limit again */
        limit_mb(want_mb);
        return fp_layout_mb(want_mb);
    }
    int a4 = 0, a8 = 0;
    if (n >= 0x800000) { limit_mb(8); a4 = alias_at(0x400000); }
    if (n >= 0x1000000 && !a4) { limit_mb(16); a8 = alias_at(0x800000); }
    return fp_layout_pick(n, a4, a8);
}

esp_err_t fw_probe_high(const xzg_layout_t *lay)
{
    if (lay->flash_mb <= 4) return ESP_OK;
    const uint32_t at[] = {lay->loader_off, lay->certs_off + XZG_CERTS_SIZE - SEC};   /* beyond table A, unused so far */
    for (int i = 0; i < 2; i++) {
        for (int k = 0; k < SEC; k++) s_buf[k] = (uint8_t)(k * 7 + (k >> 8) + i);
        esp_err_t e = esp_flash_erase_region(NULL, at[i], SEC);
        if (e == ESP_OK) e = write_verify(at[i], s_buf, SEC);
        if (e == ESP_OK) e = esp_flash_erase_region(NULL, at[i], SEC);
        if (e != ESP_OK) return e;
    }
    return fw_blank(lay->loader_off, SEC) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

/* ---- checks ---- */
enum fp_table_kind fw_table_check(const uint8_t *t, const xzg_layout_t **lay)
{
    int n;
    enum fp_table_kind k = fp_table_classify(t, FP_TABLE_LEN, lay, &n);
    if (k == FP_TABLE_UNKNOWN) return k;
    md5_context_t c; uint8_t d[16];   /* 0xEBEB + 14 x 0xFF + md5(entries) */
    esp_rom_md5_init(&c); esp_rom_md5_update(&c, t, n * 32); esp_rom_md5_final(d, &c);
    return memcmp(d, t + n * 32 + 16, 16) ? FP_TABLE_UNKNOWN : k;
}

enum fp_table_kind fw_table_read(const xzg_layout_t **lay)
{
    if (lay) *lay = NULL;
    if (esp_flash_read(NULL, s_buf, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return FP_TABLE_UNKNOWN;
    return fw_table_check(s_buf, lay);
}

esp_err_t fw_running(uint32_t *slot, uint32_t *bsize)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    esp_image_metadata_t md;
    if (!run) return ESP_ERR_NOT_FOUND;
    const esp_partition_pos_t pos = {.offset = run->address, .size = run->size};
    *slot = run->address;
    if (esp_image_get_metadata(&pos, &md) != ESP_OK) return ESP_FAIL;
    *bsize = md.image_len;
    return ESP_OK;
}

bool fw_blank(uint32_t addr, uint32_t len)
{
    for (uint32_t o = 0; o < len; o += SEC) {
        if (esp_flash_read(NULL, s_rb, addr + o, SEC) != ESP_OK) return false;
        for (int i = 0; i < SEC; i++) if (s_rb[i] != 0xFF) return false;
    }
    return true;
}

esp_err_t fw_make_blank(uint32_t addr, uint32_t len)
{
    for (uint32_t o = 0; o < len; o += SEC)
        if (!fw_blank(addr + o, SEC) && esp_flash_erase_region(NULL, addr + o, SEC) != ESP_OK) return ESP_FAIL;
    return fw_blank(addr, len) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

static esp_err_t sha_region(uint32_t addr, uint32_t len, uint8_t out[32])
{
    psa_crypto_init();
    psa_hash_operation_t h = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&h, PSA_ALG_SHA_256) != PSA_SUCCESS) return ESP_FAIL;
    esp_err_t e = ESP_OK;
    for (uint32_t o = 0, n; o < len && e == ESP_OK; o += n) {
        n = len - o < SEC ? len - o : SEC;
        e = esp_flash_read(NULL, s_rb, addr + o, n);
        if (e == ESP_OK && psa_hash_update(&h, s_rb, n) != PSA_SUCCESS) e = ESP_FAIL;
    }
    size_t sl = 0;
    if (psa_hash_finish(&h, out, 32, &sl) != PSA_SUCCESS && e == ESP_OK) e = ESP_FAIL;
    return e;
}

bool fw_sha_is(uint32_t addr, uint32_t len, const uint8_t sha[32])
{
    uint8_t d[32];
    return len && sha_region(addr, len, d) == ESP_OK && !memcmp(d, sha, 32);
}

/* ---- journal ---- */
esp_err_t fw_journal_read(struct fp_jrec *last, int *next)
{
    if (esp_flash_read(NULL, s_buf, FP_JOURNAL, SEC) != ESP_OK) return ESP_FAIL;
    int n = fp_journal_scan(s_buf, last);
    if (next) *next = n;
    return ESP_OK;
}

/* The new record is written before anything old goes away, except when the sector is full: then the caller's state is the
   only thing lost by a cut, see README "Journal". */
static esp_err_t journal_room(struct fp_jrec *last, int *n)
{
    if (fw_journal_read(last, n) != ESP_OK) return ESP_FAIL;
    if (*n <= (int)(SEC / FP_JREC_SIZE) - 8) return ESP_OK;
    if (esp_flash_erase_region(NULL, FP_JOURNAL, SEC) != ESP_OK) return ESP_FAIL;
    *n = 0;
    if (last->state == FP_ST_NONE) return ESP_OK;
    uint8_t rec[FP_JREC_SIZE];
    fp_jrec_encode(last, rec);
    return write_verify(FP_JOURNAL + (*n)++ * FP_JREC_SIZE, rec, FP_JREC_SIZE);
}

esp_err_t fw_journal_append(const struct fp_jrec *r)
{
    struct fp_jrec last, w = *r; int n;
    if (journal_room(&last, &n) != ESP_OK) return ESP_FAIL;
    w.seq = last.seq + 1;
    uint8_t rec[FP_JREC_SIZE];
    fp_jrec_encode(&w, rec);
    return write_verify(FP_JOURNAL + n * FP_JREC_SIZE, rec, FP_JREC_SIZE);
}

/* ---- writers ---- */
esp_err_t fw_install(uint32_t addr, uint32_t size, fw_read_cb cb, void *ctx, const uint8_t sha[32])
{
    for (uint32_t off = 0; off < size; off += SEC) {
        uint32_t want = size - off < SEC ? size - off : SEC, n = 0;
        for (int k; n < want; n += k)
            if ((k = cb(ctx, s_buf + n, want - n)) <= 0) return ESP_ERR_NOT_FINISHED;
        memset(s_buf + want, 0xFF, SEC - want);
        esp_err_t e = esp_flash_erase_region(NULL, addr + off, SEC);
        if (e == ESP_OK) e = write_verify(addr + off, s_buf, SEC);
        if (e != ESP_OK) return e;
    }
    return fw_sha_is(addr, size, sha) ? ESP_OK : ESP_ERR_INVALID_CRC;   /* from the flash, not from the stream */
}

static bool selfcopy_equal(uint32_t len)
{
    uint8_t a[32];
    return sha_region(FP_LEG_APP1, len, a) == ESP_OK && fw_sha_is(FP_LEG_APP0, len, a);
}

esp_err_t fw_selfcopy(uint32_t len)
{
    len = (len + SEC - 1) & ~(SEC - 1);
    if (!len || len > FP_LEG_SLOT_SIZE) return ESP_ERR_INVALID_ARG;
    if (selfcopy_equal(len)) return ESP_OK;
    for (uint32_t o = 0; o < len; o += SEC) {
        esp_err_t e = esp_flash_read(NULL, s_buf, FP_LEG_APP1 + o, SEC);
        if (e == ESP_OK) e = esp_flash_erase_region(NULL, FP_LEG_APP0 + o, SEC);
        if (e == ESP_OK) e = write_verify(FP_LEG_APP0 + o, s_buf, SEC);
        if (e != ESP_OK) return e;
        if (o % 0x10000 == 0) vTaskDelay(1);   /* let the web server / idle task run */
    }
    return selfcopy_equal(len) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

esp_err_t fw_otadata_select(int slot, uint32_t state)
{
    uint8_t c0[32], c1[32], o[32]; int i;
    if (esp_flash_read(NULL, c0, FP_OTADATA_ADDR, 32) != ESP_OK || esp_flash_read(NULL, c1, FP_OTADATA_ADDR + SEC, 32) != ESP_OK)
        return ESP_FAIL;
    int r = fp_ota_build(c0, c1, slot, state, o, &i);
    if (r <= 0) return r ? ESP_ERR_INVALID_ARG : ESP_OK;
    if (esp_flash_erase_region(NULL, FP_OTADATA_ADDR + i * SEC, SEC) != ESP_OK) return ESP_FAIL;
    return write_verify(FP_OTADATA_ADDR + i * SEC, o, 32);
}

esp_err_t fw_bootloader_check(const uint8_t *bl, size_t len, uint32_t mb)
{
    if (len < sizeof(esp_image_header_t) || len > FP_BOOT_MAX) return ESP_ERR_INVALID_SIZE;
    const esp_image_header_t *h = (const esp_image_header_t *)bl;
    if (h->magic != ESP_IMAGE_HEADER_MAGIC) return ESP_ERR_INVALID_VERSION;
    if (h->chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID) return ESP_ERR_NOT_SUPPORTED;
    /* the bootloader rejects a table that goes beyond the size in its own header */
    if (h->spi_size != (mb == 16 ? ESP_IMAGE_FLASH_SIZE_16MB : mb == 8 ? ESP_IMAGE_FLASH_SIZE_8MB : ESP_IMAGE_FLASH_SIZE_4MB)) return ESP_ERR_INVALID_SIZE;
    return ESP_OK;
}

/* ================= finisher: IRAM code, DRAM data, no logging, ROM flash API only ================= */
/* Zero-initialised finisher buffers are plain .bss: .bss always lives in internal DRAM (never flash or PSRAM),
 * so it stays reachable with the cache off. DRAM_ATTR would put them into .dram1 (= .data) and store 70+ KB of
 * zeros in the image. Only f_wdt (non-zero initialiser) keeps DRAM_ATTR. */
static uint32_t f_rb[SEC / 4];
static uint32_t f_tbl_new[FP_TABLE_LEN / 4], f_tbl_old[FP_TABLE_LEN / 4];
static uint32_t f_bl_new[FP_BOOT_MAX / 4], f_bl_old[FP_BOOT_MAX / 4];
static uint32_t f_jrec[2][FP_JREC_SIZE / 4];
static struct {
    uint32_t bl_len, j_addr, j_n;
    bool bl, tbl;                     /* still differs from the target: write it */
} f;

/* Watchdogs. With caches + interrupts off for about half a second nothing can feed
   the interrupt WDT (TG1 MWDT, 300 ms, fed from the tick ISR), the task WDT (TG0 MWDT) or the RTC WDT (left armed by the
   bootloader, CONFIG_BOOTLOADER_WDT_TIME_MS). First hardware run: TG1WDT_SYS_RESET right after "caches off now".
   Choice: DISABLE all three before the finisher (feeding alone needs a per-sector bound we cannot guarantee: one ROM erase
   can take up to ~400 ms > 300 ms int-WDT), and additionally feed between the steps (harmless when disabled, and a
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

/* Bootloader first: the new one starts the legacy table as well, but the old one refuses a table that goes beyond the 4 MB
   of its header. otadata last: blank = the factory partition (loader). Resets on success, else a negative step code. */
static IRAM_ATTR __attribute__((noinline)) int finisher(void)
{
    if (f.bl) {
        if (f_region(FP_BOOT_ADDR, f_bl_new, f.bl_len, FP_BOOT_MAX, f_bl_old)) return -1;
        f_journal(0);
    }
    f_wdt_feed();
    if (f.tbl) {
        if (f_region(FP_TABLE_ADDR, f_tbl_new, FP_TABLE_LEN, SEC, f_tbl_old)) return -2;
        f_journal(1);
    }
    f_wdt_feed();
    if (f_erase(FP_OTADATA_ADDR, 2 * SEC)) return -3;   /* cut in between: one entry left or none, both start something good */
    esp_rom_software_reset_system();
    return 0;
}

/* The whole caches-off window lives in IRAM: no instruction after the cache disable may be fetched from flash. */
static IRAM_ATTR __attribute__((noinline)) int finisher_run(void)
{
    spi_flash_disable_interrupts_caches_and_other_cpu();
    f_wdt_off();
    int rc = finisher();
    spi_flash_enable_interrupts_caches_and_other_cpu();
    return rc;
}

esp_err_t fw_finish(const xzg_layout_t *lay, const struct fp_jrec *rec, const uint8_t *new_table, const uint8_t *bl, size_t bl_len)
{
    const xzg_layout_t *tl = NULL;
    if (fw_bootloader_check(bl, bl_len, lay->flash_mb) != ESP_OK) return ESP_ERR_INVALID_VERSION;
    if (fw_table_check(new_table, &tl) != FP_TABLE_TARGET || tl->flash_mb != lay->flash_mb) return ESP_ERR_INVALID_ARG;
    /* everything the finisher needs is prepared here, in task context */
    memset(&f, 0, sizeof f);
    if (esp_flash_read(NULL, f_tbl_old, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK || esp_flash_read(NULL, f_bl_old, FP_BOOT_ADDR, FP_BOOT_MAX) != ESP_OK)
        return ESP_FAIL;
    const xzg_layout_t *ol = NULL;
    enum fp_table_kind old = fw_table_check((const uint8_t *)f_tbl_old, &ol);
    if (old == FP_TABLE_UNKNOWN || (old == FP_TABLE_TARGET && ol->flash_mb != lay->flash_mb)) return ESP_ERR_INVALID_STATE;
    memcpy(f_tbl_new, new_table, FP_TABLE_LEN);
    memset(f_bl_new, 0xFF, sizeof f_bl_new);
    memcpy(f_bl_new, bl, bl_len);
    f.bl_len = (bl_len + 3) & ~3u;
    f.tbl = old != FP_TABLE_TARGET;
    f.bl = f.tbl && memcmp(f_bl_new, f_bl_old, f.bl_len);   /* with the new table running the bootloader has proven itself */
    struct fp_jrec last; int next;
    if (journal_room(&last, &next) != ESP_OK) return ESP_FAIL;
    f.j_addr = FP_JOURNAL + next * FP_JREC_SIZE;
    for (int i = 0; i < 2; i++) {
        struct fp_jrec r = *rec;
        r.state = i ? FP_ST_DONE : FP_ST_BOOTLOADER;
        r.seq = last.seq + 1 + i;
        fp_jrec_encode(&r, (uint8_t *)f_jrec[i]);
    }
    printf("fw: finisher: bootloader %s, table %s (%u MB); caches off now\n", f.bl ? "write" : "ok", f.tbl ? "write" : "ok", lay->flash_mb);
    fflush(stdout);   /* printed before the caches go off */
    int rc = finisher_run();
    f_wdt_restore_mwdt();
    printf("fw: finisher failed at step %d\n", rc);
    return ESP_FAIL;
}
