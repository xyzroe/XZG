#include "bridge_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "certs_fmt.h"
#include "esp_flash.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "nvs.h"
#include "psa/crypto.h"

#define NS_BR  "bridge"
#define K_SHA  "ldr_sha"    /* blob, SHA-256 of the loader image that was installed and verified */
#define K_SIZE "ldr_size"   /* u32 */
#define K_FIN  "fin"        /* u8, finisher runs under the new table without a sign of life from the loader */

static void sha256(const uint8_t *d, size_t n, uint8_t out[32])
{
    psa_hash_operation_t h = PSA_HASH_OPERATION_INIT;
    size_t l = 0;
    memset(out, 0, 32);
    psa_crypto_init();
    if (psa_hash_setup(&h, PSA_ALG_SHA_256) != PSA_SUCCESS || psa_hash_update(&h, d, n) != PSA_SUCCESS) return;
    psa_hash_finish(&h, out, 32, &l);
}

static bool certs_ok(uint32_t addr)
{
    uint8_t *b = malloc(CERTS_COPY);
    bool ok = false;
    for (int i = 0; b && i < 2 && !ok; i++)
        ok = esp_flash_read(NULL, b, addr + i * CERTS_COPY, CERTS_COPY) == ESP_OK && certs_copy_valid(b, sha256);
    free(b);
    return ok;
}

static bool loader_ok(const xzg_layout_t *lay)
{
    nvs_handle_t h;
    uint8_t sha[32];
    uint32_t n = 0;
    size_t l = sizeof sha;
    if (nvs_open(NS_BR, NVS_READONLY, &h) != ESP_OK) return false;
    bool have = nvs_get_u32(h, K_SIZE, &n) == ESP_OK && nvs_get_blob(h, K_SHA, sha, &l) == ESP_OK && l == 32 && n && n <= XZG_LOADER_SIZE;
    nvs_close(h);
    /* the hash says it is the file of the release, the image check that the bootloader will take it */
    uint32_t len = 0;
    return have && fw_sha_is(lay->loader_off, n, sha) && fw_image_check(NULL, lay->loader_off, XZG_LOADER_SIZE, &len) == ESP_OK && len == n;
}

static bool marker(void)
{
    nvs_handle_t h;
    uint32_t v = 0;
    if (nvs_open("storage", NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_u32(h, "migrated", &v) == ESP_OK && v;
    nvs_close(h);
    return ok;
}

/* the command is complete; its state does not matter, br_core_finish() sets it back to pending */
static bool cmd_ok(void)
{
    nvs_handle_t h;
    static const char *url[] = {LDR_K_URL, LDR_K_FS_URL}, *size[] = {LDR_K_SIZE, LDR_K_FS_SIZE}, *sha[] = {LDR_K_SHA, LDR_K_FS_SHA};
    uint8_t v = 0, op = 0, d[32];
    if (nvs_open(LDR_NS, NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_u8(h, LDR_K_VER, &v) == ESP_OK && v == LDR_PROTO && nvs_get_u8(h, LDR_K_OP, &op) == ESP_OK && op == LDR_OP_APP_FS_URL;
    for (int i = 0; ok && i < 2; i++) {
        size_t ul = 0, sl = sizeof d;
        uint32_t n = 0;
        ok = nvs_get_str(h, url[i], NULL, &ul) == ESP_OK && ul > 8 && ul <= LDR_URL_MAX + 1 && nvs_get_u32(h, size[i], &n) == ESP_OK && n &&
             nvs_get_blob(h, sha[i], d, &sl) == ESP_OK && sl == 32;
    }
    nvs_close(h);
    return ok;
}

static bool blanks_ok(const xzg_layout_t *l)
{
    return fw_blank(l->persist_off, l->persist_size) && fw_blank(l->webfs_off, 2 * FP_SECTOR) && fw_blank(l->coredump_off, FP_SECTOR);
}

/* with the new table in place `persist` may be in use: from then on it is neither checked nor erased */
static bool ready(const struct br_core *c)
{
    return cmd_ok() && certs_ok(c->lay->certs_off) && loader_ok(c->lay) && fw_loader_fits(c->lay) && (c->table == FP_TABLE_TARGET || blanks_ok(c->lay));
}

static esp_err_t journal(struct br_core *c, enum fp_state st)
{
    if (c->j.state == st && c->j.slot == c->slot && c->j.flash_mb == c->lay->flash_mb) return ESP_OK;
    const struct fp_jrec r = {.state = st, .slot = c->slot, .bridge_size = c->bridge_size, .flash_mb = c->lay->flash_mb};
    esp_err_t e = fw_journal_append(&r);
    if (e == ESP_OK) c->j = r;
    return e;
}

static uint8_t fin_count(void)
{
    nvs_handle_t h;
    uint8_t n = 0, v;
    if (nvs_open(LDR_NS, NVS_READONLY, &h) == ESP_OK) {   /* the loader writes this at every start: it does run */
        bool alive = nvs_get_u8(h, LDR_K_LPROTO, &v) == ESP_OK;
        nvs_close(h);
        if (alive) return 0;
    }
    if (nvs_open(NS_BR, NVS_READONLY, &h) != ESP_OK) return 0;
    if (nvs_get_u8(h, K_FIN, &n) != ESP_OK) n = 0;
    nvs_close(h);
    return n;
}

static esp_err_t fin_set(uint8_t n)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    nvs_erase_key(h, LDR_K_LPROTO);                       /* only a new sign of life counts */
    e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) e = nvs_open(NS_BR, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_u8(h, K_FIN, n);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

static esp_err_t decide(struct br_core *c)
{
    const xzg_layout_t *tl;
    uint32_t running = 0;
    c->table = fw_table_read(&tl);
    if (fw_running(&running, &c->bridge_size) != ESP_OK || fw_journal_read(&c->j) != ESP_OK) return ESP_FAIL;
    c->slot = running;
    if (c->table == FP_TABLE_OLD) c->src = fw_src();
    struct fp_observed o = {.table = c->table, .running_slot = running, .app1 = c->src ? c->src->app1 : 0, .j_state = c->j.state, .j_slot = c->j.slot, .marker = marker()};
    c->next = fp_next(&o);
    if (c->next == FP_DO_REFUSE) return ESP_OK;
    if (c->next != FP_DO_FRESH && c->src && (c->src->idf || br_core_legacy_settings())) {
        /* new areas inside the old table: the loader overwrites the end of app1 first, so an image that ends before it proves nothing */
        const xzg_layout_t *jl = fp_layout_mb(c->j.flash_mb);
        if (!jl) jl = fp_layout_mb(c->src->mb);
        uint32_t min_end = running == FP_APP0 && jl->flash_mb <= c->src->mb ? jl->loader_off : 0;
        o.legacy = fw_other_app(running, c->bridge_size, min_end);
        c->next = fp_next(&o);
    }
    bool past = c->next != FP_DO_FRESH;
    uint32_t mb = tl ? tl->flash_mb : past && fp_layout_mb(c->j.flash_mb) ? c->j.flash_mb : 0;
    c->lay = fw_layout(mb, &c->phys);
    if (c->src && c->lay->flash_mb < c->src->mb) { c->next = FP_DO_REFUSE; return ESP_OK; }   /* id unreadable or chip smaller than the old table */
    if (past && !tl) c->slot = c->j.slot;
    if (c->next == FP_DO_STAGE) {
        o.ready = ready(c);
        c->next = fp_next(&o);
        if (c->next == FP_DO_FINISH && c->table == FP_TABLE_TARGET && fin_count() >= BR_FIN_MAX) {
            c->refused = true;
            c->next = FP_DO_STAGE;
        }
    }
    return ESP_OK;
}

esp_err_t br_core_start(struct br_core *c)
{
    memset(c, 0, sizeof *c);
    c->single_core = !fw_dual_core();
    return decide(c);
}

/* One core and no release for it: the old firmware must stay. Behind the point of no return the only way is forward: the bridge
   itself runs on one core, and ready() lets nothing else than a single-core loader take over. */
static bool blocked(const struct br_core *c) { return c->single_core && !c->solo_ok && c->next == FP_DO_FRESH; }

bool br_core_past_blind(void)
{
    struct fp_jrec j;
    if (fw_table_read(NULL) == FP_TABLE_TARGET || fw_journal_read(&j) != ESP_OK) return true;
    return j.state >= FP_ST_SELFCOPYING && j.state < FP_ST_DONE;
}

void br_core_loader_blind(void)
{
    static RTC_NOINIT_ATTR uint32_t tries, inv;
    const xzg_layout_t *l;
    if (fw_table_read(&l) != FP_TABLE_TARGET || !l || !fw_layout(l->flash_mb, NULL) || !fw_loader_fits(l)) return;
    if (tries != ~inv) tries = 0;
    if (tries >= BR_FIN_MAX || fw_image_check(NULL, l->loader_off, XZG_LOADER_SIZE, NULL) != ESP_OK) return;
    inv = ~++tries;
    if (fw_otadata_blank() == ESP_OK) esp_rom_software_reset_system();
}

/* leftovers of an earlier migration: marker, counters, loader hash */
static esp_err_t forget(void)
{
    nvs_handle_t h;
    esp_err_t e = ESP_OK;
    if (marker()) {
        if ((e = nvs_open("storage", NVS_READWRITE, &h)) != ESP_OK) return e;
        e = nvs_erase_key(h, "migrated");
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e == ESP_OK && nvs_open(NS_BR, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, K_FIN); nvs_erase_key(h, K_SHA); nvs_erase_key(h, K_SIZE);
        e = nvs_commit(h);
        nvs_close(h);
    }
    return e;
}

esp_err_t br_core_prechecked(struct br_core *c)
{
    esp_err_t e;
    if (blocked(c)) return ESP_ERR_NOT_SUPPORTED;
    if (fw_probe_high(c->lay) != ESP_OK) {   /* the id promises more than the chip can do */
        printf("bridge: flash above %u MB is not usable, using the %u MB layout\n", c->src->mb, c->src->mb);
        c->lay = fp_layout_mb(c->src->mb);
    }
    if ((e = journal(c, FP_ST_PRECHECKED)) != ESP_OK) return e;      /* first the journal: without it the marker means nothing */
    return forget();
}

bool br_core_loader_is(const struct br_core *c, const struct br_file *f) { return fw_sha_is(c->lay->loader_off, f->size, f->sha); }

esp_err_t br_core_retry(struct br_core *c)
{
    if (blocked(c)) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t e = fw_otadata_select(0, FP_OTA_IMG_VALID);   /* the bridge starts while there is no loader */
    if (e == ESP_OK) e = fin_set(0);
    if (e == ESP_OK) e = fw_make_blank(c->lay->loader_off, FP_SECTOR);
    if (e == ESP_OK) c->refused = false;
    return e;
}

int br_core_plan(struct br_core *c, const struct br_release *r)
{
    c->solo_ok = c->single_core && r->solo;
    if (c->single_core != r->solo) return FP_E_CORES;
    return fp_make_plan(c->src ? c->src : fw_src(), c->slot, c->bridge_size, c->lay, r->loader.size, &c->plan);
}

esp_err_t br_core_commit(struct br_core *c)
{
    nvs_handle_t h;
    if (blocked(c)) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t e = fw_otadata_select(c->slot != FP_APP0, FP_OTA_IMG_VALID);
    if (e == ESP_OK) e = nvs_open("storage", NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_u32(h, "migrated", 1);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK && !marker() ? ESP_FAIL : e;
}

esp_err_t br_core_selfcopy(struct br_core *c)
{
    if (blocked(c)) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t e = c->j.state >= FP_ST_SELFCOPIED ? ESP_OK : journal(c, FP_ST_SELFCOPYING);
    if (e == ESP_OK) e = fw_selfcopy(c->bridge_size);
    if (e == ESP_OK && c->j.state < FP_ST_SELFCOPIED) e = journal(c, FP_ST_SELFCOPIED);
    return e == ESP_OK ? fw_otadata_select(0, FP_OTA_IMG_VALID) : e;
}

static esp_err_t cmd_write(const struct br_release *r, const char *app_url, const char *fs_url)
{
    nvs_handle_t h;
    if (strlen(app_url) > LDR_URL_MAX || strlen(fs_url) > LDR_URL_MAX) return ESP_ERR_INVALID_SIZE;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_erase_all(h);
    if (!e) e = nvs_set_u8(h, LDR_K_VER, LDR_PROTO);
    if (!e) e = nvs_set_str(h, LDR_K_URL, app_url);
    if (!e) e = nvs_set_u32(h, LDR_K_SIZE, r->app.size);
    if (!e) e = nvs_set_blob(h, LDR_K_SHA, r->app.sha, 32);
    if (!e) e = nvs_set_str(h, LDR_K_FS_URL, fs_url);
    if (!e) e = nvs_set_u32(h, LDR_K_FS_SIZE, r->fs.size);
    if (!e) e = nvs_set_blob(h, LDR_K_FS_SHA, r->fs.sha, 32);
    if (!e) e = nvs_set_u32(h, LDR_K_SEQ, 1);
    if (!e) e = nvs_set_u8(h, LDR_K_STATE, LDR_ST_PENDING);
    if (!e) e = nvs_set_u8(h, LDR_K_OP, LDR_OP_APP_FS_URL);   /* last: makes the command live */
    if (!e) e = nvs_commit(h);
    nvs_close(h);
    return e != ESP_OK ? e : cmd_ok() ? ESP_OK : ESP_FAIL;
}

/* the loader may have run already and marked it failed; app0 still holds this bridge, so nothing of it is done */
static esp_err_t cmd_pending(void)
{
    nvs_handle_t h;
    static const char *keys[] = {LDR_K_DONE, LDR_K_TRIES, LDR_K_ERR, LDR_K_MSG, LDR_K_TOKEN};
    uint8_t st = 0xFF;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) nvs_erase_key(h, keys[i]);
    if (nvs_get_u8(h, LDR_K_STATE, &st) != ESP_OK || st != LDR_ST_PENDING) e = nvs_set_u8(h, LDR_K_STATE, LDR_ST_PENDING);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

#define BAD(...) do { snprintf(err, errlen, __VA_ARGS__); return e; } while (0)

esp_err_t br_core_stage(struct br_core *c, const struct br_release *r, const char *app_url, const char *fs_url, br_get_cb get, void *ctx,
                        char *err, int errlen)
{
    esp_err_t e = ESP_ERR_INVALID_STATE;
    const xzg_layout_t *l = c->lay;
    bool old = c->table == FP_TABLE_OLD;
    uint32_t running = 0, n;
    err[0] = 0;
    if (c->single_core != r->solo || blocked(c)) BAD("single-core chip and release do not match");
    if (br_core_plan(c, r) != FP_OK) BAD("no plan for this image");
    if (fw_running(&running, &n) != ESP_OK || running != FP_APP0) BAD("the bridge does not run from app0");
    /* the bridge must be what starts until everything is in place (also when a damaged loader let us in here) */
    if ((e = fw_otadata_select(0, FP_OTA_IMG_VALID)) != ESP_OK) BAD("otadata write 0x%x", e);
    if (old && c->j.state != FP_ST_ARMED && c->j.state != FP_ST_BOOTLOADER && (e = journal(c, FP_ST_STAGING)) != ESP_OK) BAD("journal write 0x%x", e);

    if (!fw_sha_is(l->loader_off, r->loader.size, r->loader.sha) &&
        (e = get(ctx, &r->loader, BR_PROJECT_LDR, l->loader_off, err, errlen)) != ESP_OK) return e;
    if (!fw_sha_is(l->certs_off, r->certs.size, r->certs.sha) &&
        (e = get(ctx, &r->certs, NULL, l->certs_off, err, errlen)) != ESP_OK) return e;
    e = fw_image_check(NULL, l->loader_off, XZG_LOADER_SIZE, &n);
    if (e != ESP_OK || n != r->loader.size) BAD("%s: not a complete firmware image (0x%x)", r->loader.file, e);
    e = ESP_ERR_INVALID_CRC;
    if (!certs_ok(l->certs_off)) BAD("the certificates of this release are not valid");
    if (old)
        for (int i = FP_R_PERSIST; i < FP_R_N; i++)
            if ((e = fw_make_blank(c->plan.w[i].addr, c->plan.w[i].len)) != ESP_OK) BAD("erase at 0x%lx failed", (unsigned long)c->plan.w[i].addr);

    nvs_handle_t h;
    if ((e = nvs_open(NS_BR, NVS_READWRITE, &h)) == ESP_OK) {
        e = nvs_set_u32(h, K_SIZE, r->loader.size);
        if (!e) e = nvs_set_blob(h, K_SHA, r->loader.sha, 32);
        if (!e) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e != ESP_OK) BAD("NVS write 0x%x", e);
    if (!(c->src && c->src->idf) && br_core_erase_legacy()) printf("bridge: old settings could not be erased (harmless)\n");   /* also makes room in NVS */
    if ((e = cmd_write(r, app_url, fs_url)) != ESP_OK) BAD("loader command 0x%x", e);
    e = ESP_ERR_INVALID_CRC;
    if (!ready(c)) BAD("verification failed");
    return ESP_OK;
}

enum fw_fin br_core_finish(struct br_core *c, const uint8_t *table, const uint8_t *bl, size_t bl_len)
{
    if (blocked(c) || !ready(c)) return FW_FIN_REFUSED;
    uint8_t n = c->table == FP_TABLE_TARGET ? fin_count() + 1 : 0;
    if (cmd_pending() != ESP_OK || fin_set(n) != ESP_OK) return FW_FIN_REFUSED;
    if (c->table == FP_TABLE_OLD && c->j.state != FP_ST_BOOTLOADER && journal(c, FP_ST_ARMED) != ESP_OK) return FW_FIN_REFUSED;
    const struct fp_jrec r = {.slot = c->slot, .bridge_size = c->bridge_size, .flash_mb = c->lay->flash_mb};
    return fw_finish(c->lay, &r, table, bl, bl_len);
}
