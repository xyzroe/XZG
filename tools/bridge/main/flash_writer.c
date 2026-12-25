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
#include "esp_rom_serial_output.h"
#include "esp_rom_sys.h"
#include "esp_app_format.h"
#include "esp_chip_info.h"
#include "esp_cpu.h"
#include "esp_image_format.h"
#include "esp_flash_chips/esp_flash_types.h"
#include "esp_private/cache_utils.h"
#include "hal/wdt_hal.h"
#include "soc/timer_group_struct.h"
#include "soc/gpio_reg.h"
#include "psa/crypto.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "../../../main/xzg_cores.h"

#define SEC FP_SECTOR

static uint8_t s_buf[SEC];   /* staging / read-back buffer (task context only) */
static uint8_t s_rb[SEC];
static const fp_src_t *s_src = &FP_SRCS[0];

const fp_src_t *fw_src(void) { return s_src; }

bool fw_dual_core(void)
{
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    return ci.cores >= 2;
}

bool fw_loader_fits(const xzg_layout_t *lay)
{
    uint8_t h[XZG_CORES_OFF + sizeof(xzg_cores_desc_t)];
    return fw_dual_core() || (esp_flash_read(NULL, h, lay->loader_off, sizeof h) == ESP_OK && !xzg_ldr_cores_check(h, sizeof h, 1));
}

static esp_err_t write_verify(uint32_t addr, const uint8_t *data, size_t len)
{
    esp_err_t e = esp_flash_write(NULL, data, addr, len);
    if (e == ESP_OK) e = esp_flash_read(NULL, s_rb, addr, len);
    if (e == ESP_OK && memcmp(s_rb, data, len)) e = ESP_ERR_INVALID_CRC;
    return e;
}

/* ---- flash size ---- */
/* The driver refuses everything above the size in the image header of the bootloader (4 MB for layout A). */
static void limit_mb(uint32_t mb) { if (esp_flash_default_chip->size < mb << 20) esp_flash_default_chip->size = mb << 20; }

static bool is_blank(const uint8_t *b) { for (int i = 0; i < SEC; i++) if (b[i] != 0xFF) return false; return true; }

/* 1 = something from the start of the flash shows up again at +off: the chip ignores that address bit. A read error counts too. */
static int alias_at(uint32_t off)
{
    const uint32_t at[] = {FP_TABLE_ADDR, FP_BOOT_ADDR, FP_APP0, s_src->app1};
    for (int i = 0; i < (s_src->app1 ? 4 : 3); i++) {
        if (esp_flash_read(NULL, s_buf, at[i], SEC) != ESP_OK || esp_flash_read(NULL, s_rb, at[i] + off, SEC) != ESP_OK) return 1;
        if (!is_blank(s_buf) && !memcmp(s_buf, s_rb, SEC)) return 1;
    }
    return 0;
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
    if (lay->flash_mb <= s_src->mb) return ESP_OK;
    const uint32_t at[] = {lay->loader_off, lay->certs_off + XZG_CERTS_SIZE - SEC};   /* beyond the old table, unused so far */
    for (int i = 0; i < 2; i++) {
        /* where the sector would land if an address bit were ignored: the same content there = do not even erase */
        uint32_t mir[2]; int nm = 0;
        for (uint32_t sz = 0x400000; sz < (uint32_t)lay->flash_mb << 20; sz <<= 1) mir[nm++] = at[i] % sz;
        for (int m = 0; m < nm; m++) {
            if (esp_flash_read(NULL, s_buf, at[i], SEC) != ESP_OK || esp_flash_read(NULL, s_rb, mir[m], SEC) != ESP_OK) return ESP_FAIL;
            if (!is_blank(s_buf) && !memcmp(s_buf, s_rb, SEC)) return ESP_ERR_INVALID_SIZE;
        }
        for (int k = 0; k < SEC; k++) s_buf[k] = (uint8_t)(k * 7 + (k >> 8) + i);
        esp_err_t e = esp_flash_erase_region(NULL, at[i], SEC);
        if (e == ESP_OK) e = write_verify(at[i], s_buf, SEC);
        for (int m = 0; m < nm && e == ESP_OK; m++) {   /* both were blank: now they must differ */
            e = esp_flash_read(NULL, s_rb, mir[m], SEC);
            if (e == ESP_OK && !memcmp(s_buf, s_rb, SEC)) e = ESP_ERR_INVALID_SIZE;
        }
        esp_err_t e2 = esp_flash_erase_region(NULL, at[i], SEC);
        if (e != ESP_OK || e2 != ESP_OK) return e != ESP_OK ? e : e2;
    }
    return fw_blank(lay->loader_off, SEC) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

/* ---- checks ---- */
enum fp_table_kind fw_table_check(const uint8_t *t, const xzg_layout_t **lay, const fp_src_t **src)
{
    int n;
    enum fp_table_kind k = fp_table_classify(t, FP_TABLE_LEN, lay, src, &n);
    if (k == FP_TABLE_UNKNOWN) return k;
    md5_context_t c; uint8_t d[16];   /* 0xEBEB + 14 x 0xFF + md5(entries) */
    esp_rom_md5_init(&c); esp_rom_md5_update(&c, t, n * 32); esp_rom_md5_final(d, &c);
    return memcmp(d, t + n * 32 + 16, 16) ? FP_TABLE_UNKNOWN : k;
}

enum fp_table_kind fw_table_read(const xzg_layout_t **lay)
{
    if (lay) *lay = NULL;
    if (esp_flash_read(NULL, s_buf, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK) return FP_TABLE_UNKNOWN;
    const fp_src_t *src = NULL;
    enum fp_table_kind k = fw_table_check(s_buf, lay, &src);
    s_src = k == FP_TABLE_OLD ? src : &FP_SRCS[0];
    if (k == FP_TABLE_OLD) limit_mb(s_src->mb);   /* its journal is at the end */
    return k;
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
static esp_err_t journal_scan(struct fp_jrec *last, int *sec, int *next)
{
    struct fp_jrec r[2];
    int n[2];
    for (int i = 0; i < 2; i++) {
        if (esp_flash_read(NULL, s_buf, s_src->journal + i * SEC, SEC) != ESP_OK) return ESP_FAIL;
        n[i] = fp_journal_scan(s_buf, &r[i]);
    }
    *sec = r[1].state != FP_ST_NONE && (r[0].state == FP_ST_NONE || r[1].seq > r[0].seq);
    *last = r[*sec];
    *next = n[*sec];
    return ESP_OK;
}

esp_err_t fw_journal_read(struct fp_jrec *last)
{
    int sec, n;
    return journal_scan(last, &sec, &n);
}

/* address for at least 8 more records. A full sector stays as it is, the other one is erased: a cut never loses the state */
static esp_err_t journal_room(struct fp_jrec *last, uint32_t *addr)
{
    int sec, n;
    if (journal_scan(last, &sec, &n) != ESP_OK) return ESP_FAIL;
    if (n > (int)(SEC / FP_JREC_SIZE) - 8) {
        sec = !sec; n = 0;
        if (esp_flash_erase_region(NULL, s_src->journal + sec * SEC, SEC) != ESP_OK) return ESP_FAIL;
    }
    *addr = s_src->journal + sec * SEC + n * FP_JREC_SIZE;
    return ESP_OK;
}

esp_err_t fw_journal_append(const struct fp_jrec *r)
{
    struct fp_jrec last, w = *r;
    uint32_t a;
    if (journal_room(&last, &a) != ESP_OK) return ESP_FAIL;
    w.seq = last.seq + 1;
    uint8_t rec[FP_JREC_SIZE];
    fp_jrec_encode(&w, rec);
    return write_verify(a, rec, FP_JREC_SIZE);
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
    return s_src->app1 && sha_region(s_src->app1, len, a) == ESP_OK && fw_sha_is(FP_APP0, len, a);
}

esp_err_t fw_selfcopy(uint32_t len)
{
    len = (len + SEC - 1) & ~(SEC - 1);
    if (!len || !s_src->app1 || len > s_src->slot_size) return ESP_ERR_INVALID_ARG;
    if (selfcopy_equal(len)) return ESP_OK;
    for (uint32_t o = 0; o < len; o += SEC) {
        esp_err_t e = esp_flash_read(NULL, s_buf, s_src->app1 + o, SEC);
        if (e == ESP_OK) e = esp_flash_erase_region(NULL, FP_APP0 + o, SEC);
        if (e == ESP_OK) e = write_verify(FP_APP0 + o, s_buf, SEC);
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

esp_err_t fw_otadata_blank(void) { return esp_flash_erase_region(NULL, FP_OTADATA_ADDR, 2 * SEC); }

/* ---- whole images: header, segments, checksum, appended SHA-256, like the bootloader does before it starts one ---- */
static esp_err_t img_read(const uint8_t *buf, uint32_t addr, uint32_t off, void *d, uint32_t n)
{
    if (!buf) return esp_flash_read(NULL, d, addr + off, n);
    memcpy(d, buf + off, n);
    return ESP_OK;
}

esp_err_t fw_image_check(const uint8_t *buf, uint32_t addr, uint32_t max, uint32_t *len)
{
    esp_image_header_t h;
    esp_chip_info_t ci;
    if (max < sizeof h + 48 || img_read(buf, addr, 0, &h, sizeof h) != ESP_OK) return ESP_ERR_INVALID_SIZE;
    if (h.magic != ESP_IMAGE_HEADER_MAGIC || !h.segment_count || h.segment_count > 16) return ESP_ERR_INVALID_VERSION;
    esp_chip_info(&ci);
    if (h.chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID || h.min_chip_rev_full > ci.revision) return ESP_ERR_NOT_SUPPORTED;
    uint32_t off = sizeof h, x = 0;
    for (int i = 0; i < h.segment_count; i++) {
        uint32_t sh[2];   /* load address, length */
        if (off > max - 8 || img_read(buf, addr, off, sh, 8) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        off += 8;
        if (sh[1] % 4 || sh[1] > max - off) return ESP_ERR_INVALID_SIZE;
        for (uint32_t end = off + sh[1], n; off < end; off += n) {
            n = end - off < SEC ? end - off : SEC;
            if (img_read(buf, addr, off, s_buf, n) != ESP_OK) return ESP_FAIL;
            for (uint32_t k = 0; k < n; k += 4) { uint32_t w; memcpy(&w, s_buf + k, 4); x ^= w; }
        }
    }
    x ^= x >> 16; x ^= x >> 8;
    off |= 15;            /* the checksum is the last byte of a 16-byte block */
    uint8_t c, want[32], got[32];
    if (off >= max || img_read(buf, addr, off, &c, 1) != ESP_OK || c != (uint8_t)(x ^ 0xEF)) return ESP_ERR_INVALID_CRC;
    off++;
    if (h.hash_appended) {
        if (max - off < 32 || img_read(buf, addr, off, want, 32) != ESP_OK) return ESP_ERR_INVALID_SIZE;
        psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
        size_t sl = 0;
        psa_crypto_init();
        if (psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS) return ESP_FAIL;
        for (uint32_t o = 0, n; o < off; o += n) {
            n = off - o < SEC ? off - o : SEC;
            if (img_read(buf, addr, o, s_buf, n) != ESP_OK || psa_hash_update(&op, s_buf, n) != PSA_SUCCESS) { psa_hash_abort(&op); return ESP_FAIL; }
        }
        if (psa_hash_finish(&op, got, 32, &sl) != PSA_SUCCESS || memcmp(got, want, 32)) return ESP_ERR_INVALID_CRC;
        off += 32;
    }
    if (len) *len = off;
    return ESP_OK;
}

esp_err_t fw_bootloader_check(const uint8_t *bl, size_t len, uint32_t mb)
{
    uint32_t n = 0;
    if (len < sizeof(esp_image_header_t) || len > FP_BOOT_MAX) return ESP_ERR_INVALID_SIZE;
    const esp_image_header_t *h = (const esp_image_header_t *)bl;
    /* the bootloader rejects a table that goes beyond the size in its own header */
    if (h->spi_size != (mb == 16 ? ESP_IMAGE_FLASH_SIZE_16MB : mb == 8 ? ESP_IMAGE_FLASH_SIZE_8MB : ESP_IMAGE_FLASH_SIZE_4MB)) return ESP_ERR_INVALID_SIZE;
    esp_err_t e = fw_image_check(bl, 0, len, &n);
    return e != ESP_OK ? e : n == len && h->hash_appended ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

/* The other slot holds a complete image that is not this bridge = the old firmware is intact. min_end: it must reach beyond
   this address, 0 = anywhere */
bool fw_other_app(uint32_t running, uint32_t bridge_size, uint32_t min_end)
{
    uint32_t other = running == FP_APP0 ? s_src->app1 : FP_APP0, n = 0;
    if (!other || fw_image_check(NULL, other, s_src->slot_size, &n) != ESP_OK || other + n <= min_end) return false;
    return n != bridge_size || !selfcopy_equal(n);   /* without the padding: the copy may have been cut there */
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
    uint32_t bl_len, j_addr, j_n, mhz;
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

/* only the sectors that differ: from an IDF bootloader of the same version it is the first one (flash size) and the last one
   (SHA-256), which keeps the time in which a power cut is fatal short */
static IRAM_ATTR int f_update(uint32_t addr, const uint32_t *data, uint32_t len)
{
    for (uint32_t o = 0; o < len; o += SEC) {
        uint32_t k = len - o < SEC ? len - o : SEC, i = 0;
        if (esp_rom_spiflash_read(addr + o, f_rb, k) != ESP_ROM_SPIFLASH_RESULT_OK) return -1;
        while (i < k / 4 && f_rb[i] == data[o / 4 + i]) i++;
        if (i == k / 4) continue;
        if (f_erase(addr + o, SEC) || f_write_verify(addr + o, data + o / 4, k)) return -1;
    }
    return 0;
}

/* 0 = new content verified, -1 = failed, old content (all of `olen`) is back, -2 = neither */
static IRAM_ATTR int f_region(uint32_t addr, const uint32_t *data, uint32_t len, uint32_t region, const uint32_t *old, uint32_t olen)
{
    if (f_update(addr, data, len) == 0) return 0;
    for (int r = 0; r < 2; r++)
        if (f_erase(addr, region) == 0 && f_write_verify(addr, data, len) == 0) return 0;
    for (int r = 0; r < 3; r++)
        if (f_erase(addr, region) == 0 && f_write_verify(addr, old, olen) == 0) return -1;
    return -2;
}

/* Bootloader first: the new one starts the old table as well, but the old one refuses a table that goes beyond the
   flash size in its header. otadata last: blank = the factory partition (loader). Resets on success, else FW_FIN_*. */
static IRAM_ATTR __attribute__((noinline)) int finisher(void)
{
    int rc;
    uint32_t t0 = esp_cpu_get_cycle_count();
    if (f.bl) {
        if ((rc = f_region(FP_BOOT_ADDR, f_bl_new, f.bl_len, FP_BOOT_MAX, f_bl_old, FP_BOOT_MAX))) return rc == -1 ? FW_FIN_RESTORED : FW_FIN_BROKEN;
        f_journal(0);
    }
    f_wdt_feed();
    uint32_t t1 = esp_cpu_get_cycle_count();
    if (f.tbl) {
        if ((rc = f_region(FP_TABLE_ADDR, f_tbl_new, FP_TABLE_LEN, SEC, f_tbl_old, FP_TABLE_LEN))) return rc == -1 ? FW_FIN_RESTORED : FW_FIN_BROKEN;
        f_journal(1);
    }
    f_wdt_feed();
    uint32_t t2 = esp_cpu_get_cycle_count();
    if (f_erase(FP_OTADATA_ADDR, 2 * SEC)) return FW_FIN_OTADATA;   /* cut in between: one entry left or none, both start something good */
    esp_rom_printf(DRAM_STR("fw: done, bootloader %u us, table %u us, otadata %u us\n"), (t1 - t0) / f.mhz, (t2 - t1) / f.mhz,
                   (esp_cpu_get_cycle_count() - t2) / f.mhz);
    esp_rom_output_tx_wait_idle(0);
    /* GPIO12 (MTDI) selects the flash voltage and is the power switch of the PHY on some boards (T-ETH-Lite), so it is high
       now. The strapping pins should be read after a power-on only; low it is right in any case. */
    REG_WRITE(GPIO_OUT_W1TC_REG, BIT(12));
    esp_rom_software_reset_system();
    return FW_FIN_REFUSED;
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

int fw_boot_diff(const uint8_t *bl, size_t len, uint32_t *crc)
{
    int n = 0;
    *crc = 0;
    if (!len || len > FP_BOOT_MAX) return -1;
    for (size_t o = 0; o < len; o += SEC) {
        size_t k = len - o < SEC ? len - o : SEC;
        if (esp_flash_read(NULL, s_buf, FP_BOOT_ADDR + o, k) != ESP_OK) return -1;
        *crc = fp_crc32_le(*crc, s_buf, k);
        n += memcmp(s_buf, bl + o, k) != 0;
    }
    return n;
}

enum fw_fin fw_finish(const xzg_layout_t *lay, const struct fp_jrec *rec, const uint8_t *new_table, const uint8_t *bl, size_t bl_len)
{
    const xzg_layout_t *tl = NULL;
    if (!fw_loader_fits(lay)) return FW_FIN_REFUSED;
    if (fw_bootloader_check(bl, bl_len, lay->flash_mb) != ESP_OK) return FW_FIN_REFUSED;
    if (fw_table_check(new_table, &tl, NULL) != FP_TABLE_TARGET || tl->flash_mb != lay->flash_mb) return FW_FIN_REFUSED;
    /* everything the finisher needs is prepared here, in task context */
    memset(&f, 0, sizeof f);
    if (esp_flash_read(NULL, f_tbl_old, FP_TABLE_ADDR, FP_TABLE_LEN) != ESP_OK || esp_flash_read(NULL, f_bl_old, FP_BOOT_ADDR, FP_BOOT_MAX) != ESP_OK)
        return FW_FIN_REFUSED;
    const xzg_layout_t *ol = NULL;
    enum fp_table_kind old = fw_table_check((const uint8_t *)f_tbl_old, &ol, NULL);
    if (old == FP_TABLE_UNKNOWN || (old == FP_TABLE_TARGET && ol->flash_mb != lay->flash_mb)) return FW_FIN_REFUSED;
    memcpy(f_tbl_new, new_table, FP_TABLE_LEN);
    memset(f_bl_new, 0xFF, sizeof f_bl_new);
    memcpy(f_bl_new, bl, bl_len);
    f.bl_len = (bl_len + 3) & ~3u;
    f.tbl = old != FP_TABLE_TARGET;
    f.bl = f.tbl && memcmp(f_bl_new, f_bl_old, f.bl_len);   /* with the new table running the bootloader has proven itself */
    uint32_t crc;
    int diff = fw_boot_diff(bl, bl_len, &crc);
    printf("fw: old bootloader CRC32 %08lx, %d sectors differ\n", (unsigned long)crc, diff);
    if (diff < 0 || (f.bl && s_src->idf && diff > FW_BOOT_DIFF_MAX)) return FW_FIN_REFUSED;
    f.mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
    struct fp_jrec last = {0};
    if (f.tbl && journal_room(&last, &f.j_addr) != ESP_OK) return FW_FIN_REFUSED;   /* under the new table there is no journal */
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
    printf("fw: finisher failed: %d\n", rc);
    return rc;
}
