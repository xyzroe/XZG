// The real flash_writer.c + bridge_core.c + flash_plan.c on an emulated chip, with a power cut inside every erase, every
// page program and every NVS write of a migration, then a restart decided by a model of the bootloader. Checked: which code
// starts, nothing outside the planned ranges changes, the end state is always the same.
#include "sim.h"
#include "bridge_core.h"
#include "certs_fmt.h"
#include "flash_writer.h"
#include "../../../main/xzg_cores.h"
#include <openssl/md5.h>
#include <openssl/sha.h>
#include <setjmp.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s (%s)\n", __FILE__, __LINE__, #c, where()); exit(1); } } while (0)
#define SEC 4096u
static const fp_src_t *S = &FP_SRCS[0];   /* old table under test */
#define JOURNAL S->journal
int TIMERG0, TIMERG1, sim_cores = 2;

/* ---------------- chip ---------------- */
static uint8_t F[16 << 20], F0[16 << 20];
static uint32_t real_size, id_size;      /* address space of the chip / size its id claims (0 = unreadable) */
static int protect_high;                 /* writes above the end of the old table have no effect */
static esp_flash_t chip;
esp_flash_t *esp_flash_default_chip = &chip;
static long ops, cut_at = -1;            /* one op = sector erase, page program or NVS write */
static uint32_t cut_addr;
static int cache_off, in_fin;
static uint32_t bad_sector;               /* erase of this sector fails (0 = none) */
static int bad_times;
static jmp_buf power;
enum { J_CUT = 1, J_RESET, J_REFUSED };
static char desc[160];
static const char *where(void) { static char b[240]; snprintf(b, sizeof b, "%s, cut at op %ld, 0x%x", desc, cut_at, cut_addr); return b; }
static uint32_t rnd(void) { static uint32_t s = 1; s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }

static const struct br_core *cur;        /* for the range check */
static uint32_t extent, load_len;
static int inside(uint32_t a, uint32_t lo, uint32_t n) { return a >= lo && a < lo + n; }
static int allowed(uint32_t a)
{
    if (in_fin) return inside(a, 0x1000, 0x7000) || inside(a, 0x8000, SEC) || inside(a, 0xE000, 0x2000) || inside(a, JOURNAL, FP_JOURNAL_LEN);
    if (inside(a, 0xE000, 0x2000) || inside(a, JOURNAL, FP_JOURNAL_LEN)) return 1;
    if (!cur) return 0;
    const xzg_layout_t *l = cur->lay;
    if (cur->next == FP_DO_FRESH && l->flash_mb > S->mb && (inside(a, l->loader_off, SEC) || inside(a, l->certs_off + 0x3000, SEC))) return 1;
    if (cur->slot == S->app1 && inside(a, FP_APP0, extent) && esp_ota_get_running_partition()->address == S->app1) return 1;
    if (inside(a, l->loader_off, (load_len + SEC - 1) & ~(SEC - 1)) || inside(a, l->certs_off, 0x4000)) return 1;
    return cur->table == FP_TABLE_OLD &&
           (inside(a, l->persist_off, l->persist_size) || inside(a, l->webfs_off, 2 * SEC) || inside(a, l->coredump_off, SEC));
}
static int op(uint32_t a) { cut_addr = a; return ops++ == cut_at; }
static uint8_t *at(uint32_t a) { return F + a % real_size; }
static void erase1(uint32_t a)
{
    if (!allowed(a)) printf("erase at 0x%x\n", a);
    CHECK(a % SEC == 0 && allowed(a));
    int cut = op(a);
    if (protect_high && a >= (uint32_t)S->mb << 20) { /* write protected: nothing happens */ }
    else if (!cut) memset(at(a), 0xFF, SEC);   /* sectors never straddle the mirror (real_size is a multiple of SEC) */
    else for (uint32_t i = 0; i < SEC; i++) if (rnd() & 1) *at(a + i) = 0xFF;   /* a cut erase leaves noise */
    if (cut) longjmp(power, J_CUT);
}
static void prog(uint32_t a, const uint8_t *s, uint32_t n)
{
    while (n) {
        uint32_t k = 256 - a % 256;
        if (k > n) k = n;
        CHECK(allowed(a));
        int cut = op(a);
        uint32_t m = cut ? rnd() % k : k;
        for (uint32_t i = 0; i < m; i++) {
            if (protect_high && a + i >= (uint32_t)S->mb << 20) continue;
            CHECK((*at(a + i) & s[i]) == s[i]);     /* NOR: programming never sets a bit */
            *at(a + i) &= s[i];
        }
        if (cut) longjmp(power, J_CUT);
        a += k; s += k; n -= k;
    }
}
esp_err_t esp_flash_get_physical_size(esp_flash_t *c, uint32_t *n) { (void)c; *n = id_size; return id_size ? ESP_OK : ESP_FAIL; }
static int bad(uint32_t a, uint32_t n) { CHECK(!cache_off); return a > chip.size || n > chip.size - a; }
esp_err_t esp_flash_read(esp_flash_t *c, void *d, uint32_t a, uint32_t n) { (void)c; if (bad(a, n)) return ESP_ERR_INVALID_ARG; for (uint32_t k; n; n -= k, a += k, d = (uint8_t *)d + k) { k = real_size - a % real_size; if (k > n) k = n; memcpy(d, at(a), k); } return 0; }
esp_err_t esp_flash_write(esp_flash_t *c, const void *s, uint32_t a, uint32_t n) { (void)c; if (bad(a, n)) return ESP_ERR_INVALID_ARG; prog(a, s, n); return 0; }
esp_err_t esp_flash_erase_region(esp_flash_t *c, uint32_t a, uint32_t n) { (void)c; if (bad(a, n)) return ESP_ERR_INVALID_ARG; for (uint32_t o = 0; o < n; o += SEC) erase1(a + o); return 0; }
int esp_rom_spiflash_erase_sector(uint32_t s) { CHECK(cache_off); if (bad_sector && s * SEC == bad_sector && bad_times) { bad_times--; return 1; } erase1(s * SEC); return 0; }
int esp_rom_spiflash_write(uint32_t a, const uint32_t *s, int n) { CHECK(cache_off && a % 4 == 0 && n % 4 == 0); prog(a, (const uint8_t *)s, n); return 0; }
int esp_rom_spiflash_read(uint32_t a, uint32_t *d, int n) { CHECK(cache_off); memcpy(d, at(a), n); return 0; }
void spi_flash_disable_interrupts_caches_and_other_cpu(void) { cache_off = in_fin = 1; }
void spi_flash_enable_interrupts_caches_and_other_cpu(void) { cache_off = in_fin = 0; }
void esp_rom_software_reset_system(void) { longjmp(power, J_RESET); }
_Static_assert(sizeof(MD5_CTX) <= sizeof(md5_context_t), "md5");
void esp_rom_md5_init(md5_context_t *c) { MD5_Init((MD5_CTX *)c); }
void esp_rom_md5_update(md5_context_t *c, const void *d, uint32_t n) { MD5_Update((MD5_CTX *)c, d, n); }
void esp_rom_md5_final(uint8_t o[16], md5_context_t *c) { MD5_Final(o, (MD5_CTX *)c); }

/* ---------------- NVS: every write is atomic, a cut comes before it ---------------- */
static struct kv { char ns[16], k[16]; uint8_t d[300]; size_t n; } N[40];
static char hns[4][16]; static int hrw[4], legacy_erased;
static void nv_op(void) { if (op(0x9000)) longjmp(power, J_CUT); }
static struct kv *kv(const char *ns, const char *k) { for (int i = 0; i < 40; i++) if (N[i].n && !strcmp(N[i].ns, ns) && !strcmp(N[i].k, k)) return &N[i]; return NULL; }
esp_err_t nvs_open(const char *ns, int rw, nvs_handle_t *h)
{
    int any = rw;
    for (int i = 0; i < 40; i++) any |= N[i].n && !strcmp(N[i].ns, ns);
    if (!any) return ESP_ERR_NOT_FOUND;
    for (int i = 0; i < 4; i++) if (!hns[i][0]) { strcpy(hns[i], ns); hrw[i] = rw; *h = i + 1; return 0; }
    CHECK(!"handle leak"); return ESP_FAIL;
}
void nvs_close(nvs_handle_t h) { hns[h - 1][0] = 0; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return 0; }
esp_err_t nvs_set(nvs_handle_t h, const char *k, const void *d, size_t n)
{
    CHECK(hrw[h - 1] && strlen(k) < 16 && n <= sizeof N[0].d);
    nv_op();
    struct kv *e = kv(hns[h - 1], k);
    for (int i = 0; !e && i < 40; i++) if (!N[i].n) e = &N[i];
    CHECK(e);
    strcpy(e->ns, hns[h - 1]); strcpy(e->k, k); memcpy(e->d, d, n); e->n = n;
    return 0;
}
esp_err_t nvs_get(nvs_handle_t h, const char *k, void *d, size_t *n)
{
    struct kv *e = kv(hns[h - 1], k);
    if (!e) return ESP_ERR_NOT_FOUND;
    if (d) { if (*n < e->n) return ESP_ERR_INVALID_SIZE; memcpy(d, e->d, e->n); }
    *n = e->n;
    return 0;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { struct kv *e = kv(hns[h - 1], k); if (!e) return ESP_ERR_NOT_FOUND; nv_op(); e->n = 0; return 0; }
esp_err_t nvs_erase_all(nvs_handle_t h) { for (int i = 0; i < 40; i++) if (N[i].n && !strcmp(N[i].ns, hns[h - 1])) { nv_op(); N[i].n = 0; } return 0; }
int br_core_legacy_settings(void) { return !legacy_erased; }
int br_core_erase_legacy(void) { nv_op(); legacy_erased = 1; return 0; }

/* ---------------- images ---------------- */
static uint8_t bridge[FP_BRIDGE_MAX], legacy[0x250000], loader[XZG_LOADER_SIZE], certs[0x4000];
static uint32_t bridge_len, legacy_len = 0xF0000;
static uint8_t oldbl[0x6580], newbl[3][0x6580], tblO[FP_TABLE_LEN], tblT[3][FP_TABLE_LEN];
static struct br_release rel;
static const char *URL_APP = "http://192.168.1.2:8000/download/20261223/app.bin", *URL_FS = "http://192.168.1.2:8000/download/20261223/fs.bin";

static void put32(uint8_t *b, uint32_t v) { for (int i = 0; i < 4; i++) b[i] = v >> 8 * i; }
/* complete image of n bytes (n % 16 == 0): two segments, checksum, SHA-256 */
static void fill(uint8_t *b, uint32_t n, uint8_t flash_code)
{
    CHECK(n % 16 == 0);
    for (uint32_t i = 0; i < n; i++) b[i] = rnd() >> 7;
    memset(b, 0, 24); b[0] = 0xE9; b[1] = 2; b[3] = flash_code << 4; b[23] = 1;
    uint32_t l2 = n - 32 - 4 - 24 - 8 - 1000 - 8;
    put32(b + 28, 1000); put32(b + 24 + 8 + 1000 + 4, l2);
    memset(b + n - 36, 0, 4);
    uint8_t x = 0xEF;
    for (uint32_t i = 32; i < 1032; i++) x ^= b[i];
    for (uint32_t i = 1040; i < 1040 + l2; i++) x ^= b[i];
    b[n - 33] = x;
    SHA256(b, n - 32, b + n - 32);
}
/* bootloader of the same IDF build with another flash size and date: differs in the first and the last sector */
static void sibling(uint8_t *b, const uint8_t *from, uint32_t n, uint8_t flash_code, uint8_t date)
{
    memcpy(b, from, n);
    b[3] = flash_code << 4; b[n - 33] ^= b[100] ^ date; b[100] = date;
    SHA256(b, n - 32, b + n - 32);
}
/* record "built for this many cores", 0 = image without one */
static void cores_rec(uint8_t *b, uint32_t n, uint8_t cores)
{
    const xzg_cores_desc_t d = {.magic = cores ? XZG_CORES_MAGIC : 0, .cores = cores};
    for (uint32_t i = 0; i < sizeof d; i++) { uint8_t v = ((const uint8_t *)&d)[i]; b[n - 33] ^= b[XZG_CORES_OFF + i] ^ v; b[XZG_CORES_OFF + i] = v; }
    SHA256(b, n - 32, b + n - 32);
}
static void loader_cores(uint8_t cores) { cores_rec(loader, load_len, cores); SHA256(loader, load_len, rel.loader.sha); }
static void table(uint8_t *t, const uint32_t (*e)[4], const char *const *names, int n)
{
    memset(t, 0xFF, FP_TABLE_LEN);
    for (int i = 0; i < n; i++) {
        uint8_t *p = t + 32 * i;
        memset(p, 0, 32);
        p[0] = 0xAA; p[1] = 0x50; p[2] = e[i][0]; p[3] = e[i][1]; put32(p + 4, e[i][2]); put32(p + 8, e[i][3]); strcpy((char *)p + 12, names[i]);
    }
    t[32 * n] = t[32 * n + 1] = 0xEB;
    MD5(t, 32 * n, t + 32 * n + 16);
}
/* the tables of the old firmware, written down here once more and not taken from FP_SRCS; bootloader for their flash size */
static void source(const fp_src_t *src)
{
    static const struct { int n; uint32_t e[8][4]; const char *names[8]; } O[FP_SRC_N] = {
        {6, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x140000}, {0, 0x11, 0x150000, 0x140000}, {1, 0x82, 0x290000, 0x160000}, {1, 3, 0x3F0000, 0x10000}},
         {"nvs", "otadata", "app0", "app1", "spiffs", "coredump"}},
        {6, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x140000}, {0, 0x11, 0x150000, 0x140000}, {1, 0x83, 0x290000, 0x150000}, {1, 3, 0x3E0000, 0x20000}},
         {"nvs", "otadata", "app0", "app1", "littlefs", "coredump"}},
        {6, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x190000}, {0, 0x11, 0x1A0000, 0x190000}, {1, 0x83, 0x330000, 0xB0000}, {1, 3, 0x3E0000, 0x20000}},
         {"nvs", "otadata", "app0", "app1", "littlefs", "coredump"}},
        {5, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x320000}, {1, 0x83, 0x330000, 0xB0000}, {1, 3, 0x3E0000, 0x20000}},
         {"nvs", "otadata", "app0", "littlefs", "coredump"}},
        {6, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x300000}, {0, 0x11, 0x310000, 0x300000}, {1, 0x83, 0x610000, 0x1D0000}, {1, 3, 0x7E0000, 0x20000}},
         {"nvs", "otadata", "app0", "app1", "littlefs", "coredump"}},
        {6, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x390000}, {0, 0x11, 0x3A0000, 0x390000}, {1, 0x83, 0x730000, 0xB0000}, {1, 3, 0x7E0000, 0x20000}},
         {"nvs", "otadata", "app0", "app1", "littlefs", "coredump"}},
        /* loader tables of nightly 20261223 (9fe0103) */
        {8, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x5A0000}, {0, 0, 0x5B0000, 0xC0000}, {1, 0x41, 0x670000, 0x80000},
             {1, 0x83, 0x6F0000, 0xF0000}, {1, 3, 0x7E0000, 0x1C000}, {1, 0x40, 0x7FC000, 0x4000}},
         {"nvs", "otadata", "app0", "loader", "persist", "littlefs", "coredump", "certs"}},
        {8, {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0xCA0000}, {0, 0, 0xCB0000, 0xC0000}, {1, 0x41, 0xD70000, 0x100000},
             {1, 0x83, 0xE70000, 0x170000}, {1, 3, 0xFE0000, 0x1C000}, {1, 0x40, 0xFFC000, 0x4000}},
         {"nvs", "otadata", "app0", "loader", "persist", "littlefs", "coredump", "certs"}},
    };
    int i = src - FP_SRCS;
    S = src;
    table(tblO, O[i].e, O[i].names, O[i].n);
    if (S->idf) sibling(oldbl, newbl[0], sizeof oldbl, S->mb == 16 ? 4 : S->mb == 8 ? 3 : 2, newbl[0][100] ^ 0x55);
    else fill(oldbl, sizeof oldbl, 2);
}
static void images(uint32_t blen, uint32_t llen)
{
    bridge_len = blen; load_len = llen; extent = (blen + SEC - 1) & ~(SEC - 1);
    memset(bridge, 0xFF, sizeof bridge); memset(loader, 0xFF, sizeof loader);
    fill(bridge, blen, 2); fill(legacy, legacy_len, 2); fill(loader, llen, 2);
    for (int i = 0; i < 3; i++) {
        /* tables as built by IDF from the CSVs (payload/), not from xzg_parts.h */
        char p[64]; snprintf(p, sizeof p, "../payload/partitions_%dmb.bin", XZG_LAYOUTS[i].flash_mb);
        FILE *f = fopen(p, "rb"); CHECK(f && fread(tblT[i], 1, FP_TABLE_LEN, f) == FP_TABLE_LEN); fclose(f);
        if (i) sibling(newbl[i], newbl[0], sizeof newbl[i], 2 + i, newbl[0][100]); else fill(newbl[0], sizeof newbl[0], 2);
    }
    source(S);
    static const char pem[] = "-----BEGIN CERTIFICATE-----";
    struct certs_hdr h = {.magic = CERTS_MAGIC, .ver = CERTS_VER, .hdr_len = CERTS_HDR, .seq = 1, .len = sizeof pem};
    SHA256((const uint8_t *)pem, sizeof pem, h.sha256);
    memset(certs, 0xFF, sizeof certs);
    for (int i = 0; i < 2; i++) { memcpy(certs + i * CERTS_COPY, &h, sizeof h); memcpy(certs + i * CERTS_COPY + CERTS_HDR, pem, sizeof pem); }
    memset(&rel, 0, sizeof rel);
    rel.loader.size = llen; loader_cores(1);
    rel.certs.size = sizeof certs; SHA256(certs, sizeof certs, rel.certs.sha);
    rel.app.size = 1700000; rel.fs.size = 0xB0000; memset(rel.app.sha, 1, 32); memset(rel.fs.sha, 2, 32);
}

/* ---------------- model of the 2nd stage bootloader ---------------- */
enum who { BRICK, LEGACY, BRIDGE, LOADER };
static esp_partition_t run_part;
const esp_partition_t *esp_ota_get_running_partition(void) { return &run_part; }
esp_err_t esp_image_get_metadata(const esp_partition_pos_t *p, esp_image_metadata_t *m) { CHECK(!memcmp(at(p->offset), bridge, bridge_len)); m->image_len = bridge_len; return 0; }
static uint32_t rd32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static enum who image(uint32_t a)
{
    if (!memcmp(at(a), bridge, bridge_len)) return BRIDGE;
    return !memcmp(at(a), legacy, legacy_len) ? LEGACY : !memcmp(at(a), loader, load_len) ? LOADER : BRICK;
}
static const xzg_layout_t *boot_tl;
static int refuse_loader;                 /* the bootloader does not like it, although every check passes */
static enum who boot(void)
{
    uint32_t mb = 0;
    if (!memcmp(F + 0x1000, oldbl, sizeof oldbl)) mb = S->mb;
    for (int i = 0; i < 3; i++) if (!memcmp(F + 0x1000, newbl[i], sizeof newbl[i])) mb = XZG_LAYOUTS[i].flash_mb;
    uint8_t d[16]; int n;
    const fp_src_t *os;
    enum fp_table_kind k = fp_table_classify(F + 0x8000, FP_TABLE_LEN, &boot_tl, &os, &n);
    CHECK(k != FP_TABLE_OLD || os == S);
    MD5(F + 0x8000, 32 * n, d);
    if (!mb || k == FP_TABLE_UNKNOWN || memcmp(d, F + 0x8000 + 32 * n + 16, 16)) return BRICK;
    if (boot_tl && boot_tl->flash_mb > mb) return BRICK;      /* "partition exceeds flash chip size" */
    chip.size = mb << 20;
    if (chip.size > id_size && id_size) return BRICK;         /* IDF: probe failed */
    /* rollback: a start that was not confirmed is over, a new one gets its only try */
    for (int i = 0; i < 2; i++) if (rd32(F + 0xE000 + i * SEC + 24) == 1 && rd32(F + 0xE000 + i * SEC) != 0xFFFFFFFF) put32(F + 0xE000 + i * SEC + 24, 4);
    uint32_t s[2] = {0}, app[2] = {FP_APP0, S->app1}, best;
    int v0 = fp_ota_entry_valid(F + 0xE000, &s[0]), v1 = fp_ota_entry_valid(F + 0xF000, &s[1]), na = boot_tl || !S->app1 ? 1 : 2;
    enum who w = BRICK;
    if (!v0 && !v1 && boot_tl && !refuse_loader && (w = image(boot_tl->loader_off)) != BRICK) { run_part.address = boot_tl->loader_off; return w; }
    best = v0 && (!v1 || s[0] > s[1]) ? s[0] : v1 ? s[1] : 1;
    for (int i = 0; i < na && w == BRICK; i++) { run_part.address = app[(best - 1 + i) % na]; w = image(run_part.address); }
    if (v0 || v1) { uint8_t *e = F + 0xE000 + (v1 && (!v0 || s[1] > s[0])) * SEC; if (rd32(e + 24) == 0) put32(e + 24, 1); }
    if (w == BRICK && boot_tl && !refuse_loader) { run_part.address = boot_tl->loader_off; w = image(run_part.address); }
    run_part.size = boot_tl ? boot_tl->app_size : S->slot_size;
    return w;
}

/* ---------------- one start of the bridge, same order as bridge_main.c ---------------- */
static int bad_download;     /* n: the n-th download is damaged */
struct src { const uint8_t *d; uint32_t n, at; int flip; };
static int rd(void *c, uint8_t *b, size_t max) { struct src *s = c; uint32_t k = s->n - s->at; if (k > 1461) k = 1461; if (k > max) k = max; memcpy(b, s->d + s->at, k); if (s->flip && s->at < 5000) b[0] ^= 1; s->at += k; return k; }
static esp_err_t get(void *ctx, const struct br_file *f, const char *project, uint32_t addr, char *err, int n)
{
    (void)ctx; (void)project;
    struct src s = {f == &rel.loader ? loader : certs, f->size, 0, bad_download && !--bad_download};
    esp_err_t e = fw_install(addr, f->size, rd, &s, f->sha);
    if (e) snprintf(err, n, "%s", "download");
    return e;
}
static struct br_core C;
static int fin_rc, start_state = -1;     /* otadata state in which the old firmware selected the bridge */
/* countdown or old firmware: everything the old firmware has must be as it was (journal and otadata excepted) */
static int past_whole;                   /* started fresh although the point of no return was passed once: IDF, new areas above the old table */
static void legacy_whole(void) {
    CHECK(!memcmp(F + 0x1000, F0 + 0x1000, 0x7000) || (past_whole && !memcmp(F + 0x1000, newbl[C.lay->flash_mb / 8], sizeof newbl[0])));
    CHECK(!legacy_erased && !memcmp(F, F0, 0x1000) && !memcmp(F + 0x8000, F0 + 0x8000, 0x6000) && !memcmp(F + 0x10000, F0 + 0x10000, JOURNAL - 0x10000)); }
static void run_bridge(void)
{
    char err[100];
    cur = NULL;
    memset(hns, 0, sizeof hns);
    long o = ops;
    CHECK(br_core_start(&C) == ESP_OK && ops == o);           /* deciding writes nothing */
    CHECK(C.next != FP_DO_REFUSE);
    cur = &C;
    if (C.refused) longjmp(power, J_REFUSED);
    if (C.next == FP_DO_FRESH) {
        past_whole = S->idf && kv("storage", "migrated");
        legacy_whole();
        if (C.single_core) CHECK(br_core_prechecked(&C) != ESP_OK && br_core_plan(&C, &rel) == FP_OK && ops == o);   /* the release first */
        CHECK(br_core_prechecked(&C) == ESP_OK && br_core_plan(&C, &rel) == FP_OK);
        legacy_whole();
        CHECK(br_core_commit(&C) == ESP_OK);
    }
    if (C.next == FP_DO_SELFCOPY || (C.next == FP_DO_FRESH && C.plan.self_copy)) { CHECK(br_core_selfcopy(&C) == ESP_OK); longjmp(power, J_RESET); }
    if (C.next != FP_DO_FINISH)
        while (br_core_stage(&C, &rel, URL_APP, URL_FS, get, NULL, err, sizeof err) != ESP_OK) CHECK(!strcmp(err, "download"));
    int i = C.lay->flash_mb == 4 ? 0 : C.lay->flash_mb == 8 ? 1 : 2;
    fin_rc = br_core_finish(&C, tblT[i], newbl[i], sizeof newbl[i]);
    if (!bad_sector) { printf("finish returned %d (%s)\n", fin_rc, where()); exit(1); }
    longjmp(power, J_RESET);
}

static int want_mb, persist_used;
static void device(uint32_t slot)
{
    for (uint32_t i = 0; i < sizeof F; i += 4) put32(F + i, rnd());
    memcpy(F + 0x1000, oldbl, sizeof oldbl); memset(F + 0x1000 + sizeof oldbl, 0xFF, 0x7000 - sizeof oldbl);
    memset(F + 0x8000, 0xFF, SEC); memcpy(F + 0x8000, tblO, sizeof tblO);
    memset(F + 0xE000, 0xFF, 0x2000);
    /* the old firmware selected the bridge: seq 1/2 in state UNDEFINED, as Arduino does */
    for (int i = 0; i < (slot == S->app1 ? 2 : 1); i++) { uint8_t *e = F + 0xE000 + i * SEC; put32(e, i + 1); put32(e + 24, start_state); put32(e + 28, fp_crc32_le(0xFFFFFFFF, e, 4)); }
    if (S->idf && S->app1) {   /* ... or as IDF does: the slot the old firmware ran from is still there as VALID */
        int b = slot == FP_APP0 ? 0 : 1;
        for (int i = 0; i < 2; i++) { uint8_t *e = F + 0xE000 + i * SEC; put32(e, i == b ? (b ? 2 : 3) : (b ? 1 : 2)); put32(e + 24, i == b ? start_state : 2); put32(e + 28, fp_crc32_le(0xFFFFFFFF, e, 4)); }
    }
    memcpy(F + slot, bridge, bridge_len);
    if (S->app1) memcpy(F + (slot == FP_APP0 ? S->app1 : FP_APP0), legacy, legacy_len);
    memcpy(F0, F, sizeof F);
    memset(N, 0, sizeof N);
    legacy_erased = 0;
}
static void done_ok(void)
{
    int i = want_mb == 4 ? 0 : want_mb == 8 ? 1 : 2;
    const xzg_layout_t *l = &XZG_LAYOUTS[i];
    CHECK(boot_tl && boot_tl->flash_mb == want_mb && !memcmp(F + 0x1000, newbl[i], sizeof newbl[i]) && !memcmp(F + 0x8000, tblT[i], FP_TABLE_LEN));
    CHECK(!memcmp(F + l->loader_off, loader, load_len) && !memcmp(F + l->certs_off, certs, sizeof certs));
    chip.size = l->flash_mb << 20;
    CHECK(!fp_ota_entry_valid(F + 0xE000, NULL) && !fp_ota_entry_valid(F + 0xF000, NULL) && fw_blank(l->webfs_off, 2 * SEC) && fw_blank(l->coredump_off, SEC));
    CHECK(persist_used || fw_blank(l->persist_off, l->persist_size));   /* the app formats only a blank one */
    CHECK(!memcmp(F, F0, 0x1000) && !memcmp(F + 0x9000, F0 + 0x9000, 0x5000) && legacy_erased == !S->idf);
    struct kv *u = kv(LDR_NS, LDR_K_URL), *v = kv(LDR_NS, LDR_K_FS_URL), *o = kv(LDR_NS, LDR_K_OP), *s = kv(LDR_NS, LDR_K_STATE);
    CHECK(u && v && o && s && !strcmp((char *)u->d, URL_APP) && !strcmp((char *)v->d, URL_FS) && o->d[0] == LDR_OP_APP_FS_URL && s->d[0] == LDR_ST_PENDING);
    CHECK(!kv(LDR_NS, LDR_K_DONE) && !kv(LDR_NS, LDR_K_TOKEN));
}

/* runs to the end with cuts at the given op numbers (counted from each start); returns the number of ops of the last start,
   -1 = brick, -2 = back in the untouched old firmware */
static int bricks, fin_cuts;
static long play(const long *cuts, int n)
{
    for (int start = 0; start < 60; start++) {
        enum who w = boot();
        if (w == BRICK) return -1;
        if (w == LEGACY) { past_whole = 0; legacy_whole(); return -2; }
        if (w == LOADER) {
            done_ok();
            nvs_handle_t h; cut_at = -1;           /* what the loader writes at every start */
            CHECK(!nvs_open(LDR_NS, NVS_READWRITE, &h)); nvs_set_u8(h, LDR_K_LPROTO, LDR_PROTO); nvs_close(h);
            return ops;
        }
        ops = 0;
        cut_at = start < n ? cuts[start] : -1;
        cache_off = in_fin = 0;
        int j = setjmp(power);
        if (!j) run_bridge();
        int fin = in_fin;
        if (j == J_REFUSED) { cut_at = -1; CHECK(br_core_retry(&C) == ESP_OK); }   /* cuts wore out the tries: button on the page */
        cache_off = in_fin = 0;
        if (j == J_CUT) {
            fin_cuts += fin;
            /* the only places where a cut may be fatal: bootloader and table, written by the finisher */
            if (boot() == BRICK) { CHECK(fin && inside(cut_addr, 0x1000, 0x8000)); bricks++; return -1; }
        }
    }
    CHECK(!"no end"); return 0;
}

static void chip_is(uint32_t real, uint32_t id, int prot, int want, int every, const char *name)
{
    real_size = real << 20; id_size = id << 20; protect_high = prot; want_mb = want;
    for (int s = 0; s < (S->app1 ? 2 : 1); s++) {
        uint32_t slot = s ? S->app1 : FP_APP0;
        snprintf(desc, sizeof desc, "[%d] %s, bridge in app%d", (int)(S - FP_SRCS), name, s);
        device(slot);
        static uint8_t keep[sizeof F]; memcpy(keep, F, real_size);
        CHECK(play(NULL, 0) >= 0);
        /* length of every start without a cut */
        long len[2] = {0}, total = 0, back = 0;
        #define AGAIN() (memcpy(F, keep, real_size), memset(N, 0, sizeof N), legacy_erased = 0)
        AGAIN();
        for (volatile int k = 0; k < 2 && boot() == BRIDGE; k++) {
            ops = 0; cut_at = -1;
            if (!setjmp(power)) run_bridge();
            cache_off = in_fin = 0; len[k] = ops;
        }
        CHECK(len[0] > 50 && (len[1] > 50) == s);
        /* every op (or every 9th) of every start */
        bricks = fin_cuts = 0;
        for (int start = 0; start <= s; start++)
            for (long c = 0; c < len[start]; c += every, total++) {
                const long cuts[2] = {start ? -1 : c, c};
                AGAIN();
                back += play(cuts, start + 1) == -2;
            }
        /* several cuts in a row at random places */
        for (int t = 0; t < 400 / every; t++) {
            long cuts[6];
            for (int k = 0; k < 6; k++) cuts[k] = rnd() % 900;
            if (t % 3 == 0) bad_download = 1 + rnd() % 2;
            AGAIN();
            int b = bricks, f = fin_cuts; play(cuts, 1 + rnd() % 6); bricks = b; fin_cuts = f;
            bad_download = 0;
        }
        printf("  %-46s -> %2d MB layout: %ld cuts, %d in the finisher, %d need USB (bootloader/table only), %ld back in the old firmware\n",
               desc, want, total, fin_cuts, bricks, back);
    }
}

/* new table in place, but the bridge starts again */
static void after(void)
{
    snprintf(desc, sizeof desc, "after the migration");
    real_size = id_size = 16 << 20; protect_high = 0; want_mb = 16;
    device(FP_APP0);
    CHECK(play(NULL, 0) >= 0);
    const xzg_layout_t *l = &XZG_LAYOUTS[2];
    persist_used = 1;
    /* the user pressed "start the app" on the loader page: otadata -> app0, command marked failed. persist is in use. */
    for (int damage = 0; damage < 2; damage++) {
        uint8_t *e = F + 0xE000; put32(e, 1); put32(e + 24, 2); put32(e + 28, fp_crc32_le(0xFFFFFFFF, e, 4));
        memcpy(F + l->persist_off, "persist data", 12);
        kv(LDR_NS, LDR_K_STATE)->d[0] = LDR_ST_FAILED;
        if (damage) { memset(F + 0xE000, 0xFF, SEC); F[l->loader_off + 70000] ^= 1; }   /* loader damaged: bootloader falls back to app0 */
        CHECK(boot() == BRIDGE);
        CHECK(play(NULL, 0) >= 0 && !memcmp(F + l->persist_off, "persist data", 12));
        long n = 0;
        for (long c = 0; c < 200; c++) {   /* and with cuts: the new table is never touched again */
            memcpy(e, (uint8_t[4]){1}, 4); put32(e, 1); put32(e + 24, 2); put32(e + 28, fp_crc32_le(0xFFFFFFFF, e, 4));
            if (damage) F[l->loader_off + 70000] ^= 1;
            CHECK(boot() == BRIDGE);
            long r = play(&c, 1); CHECK(r >= 0 && !memcmp(F + l->persist_off, "persist data", 12)); n++;
        }
        CHECK(n == 200);
    }
    persist_used = 0;
    /* old firmware flashed back over USB, journal and marker still there: a new, complete migration with countdown */
    struct kv keep[40]; memcpy(keep, N, sizeof N);
    uint8_t js[FP_JOURNAL_LEN]; memcpy(js, F + JOURNAL, sizeof js);
    device(S->app1); memcpy(F + JOURNAL, js, sizeof js); memcpy(N, keep, sizeof N);
    CHECK(boot() == BRIDGE && br_core_start(&C) == ESP_OK && C.next == FP_DO_FRESH);
    CHECK(play(NULL, 0) >= 0);
    printf("  bridge started again under the new table: ok\n");
}

/* a start of the bridge without cuts; returns how it ended */
static int once(void) { ops = 0; cut_at = -1; cache_off = in_fin = 0; int j = setjmp(power); if (!j) run_bridge(); cache_off = in_fin = 0; return j; }

static void loader_refused(void)
{
    char err[100];
    snprintf(desc, sizeof desc, "loader refused");
    want_mb = 4; real_size = id_size = 4 << 20; refuse_loader = 1;
    device(FP_APP0);
    int n = 0;
    while (boot() == BRIDGE && once() == J_RESET) CHECK(++n < 10);
    CHECK(n == 1 + BR_FIN_MAX && C.refused && C.next == FP_DO_STAGE);      /* then the page, no endless loop */
    CHECK(br_core_retry(&C) == ESP_OK && boot() == BRIDGE);
    refuse_loader = 0;
    cur = &C; CHECK(once() == J_RESET && boot() == LOADER);
    done_ok();
    /* the loader ran: its sign of life resets the count */
    for (int i = 0; i < 8; i++) {
        nvs_handle_t h; CHECK(!nvs_open(LDR_NS, NVS_READWRITE, &h)); nvs_set_u8(h, LDR_K_LPROTO, 2); nvs_close(h);
        uint8_t *e = F + 0xE000; memset(e, 0xFF, SEC); put32(e, 1); put32(e + 24, 2); put32(e + 28, fp_crc32_le(0xFFFFFFFF, e, 4));
        CHECK(boot() == BRIDGE && once() == J_RESET && boot() == LOADER);
    }
    /* damaged loader image with the right SHA-256 in the manifest: never gets to the finisher */
    device(FP_APP0); boot();
    uint8_t keep = loader[5000]; loader[5000] ^= 1; SHA256(loader, load_len, rel.loader.sha);
    CHECK(br_core_start(&C) == ESP_OK); cur = &C; ops = 0; cut_at = -1;
    CHECK(br_core_prechecked(&C) == ESP_OK && br_core_plan(&C, &rel) == FP_OK && br_core_commit(&C) == ESP_OK);
    CHECK(br_core_stage(&C, &rel, URL_APP, URL_FS, get, NULL, err, sizeof err) != ESP_OK && strstr(err, "complete"));
    CHECK(br_core_finish(&C, tblT[0], newbl[0], sizeof newbl[0]) == FW_FIN_REFUSED && boot() == BRIDGE);
    loader[5000] = keep; SHA256(loader, load_len, rel.loader.sha);
    printf("  loader refused by the bootloader: page after %d starts, damaged loader never started: ok\n", n);
}

/* power cut after `at` ops, then somebody flashes the old firmware (all but NVS and journal) over USB and enters settings */
static void reflashed(void)
{
    int fresh = 0, total = 0, two = S->app1 ? 2 : 1;
    for (int mb = S->mb; mb <= 16; mb = mb == 16 ? 32 : 16) for (int s = 0; s < two; s++) for (int up = 0; up < two; up++) for (long at = 40; at < 1100; at += 23) {
        snprintf(desc, sizeof desc, "reflashed, %d MB, app%d then app%d, cut after %ld", mb, s, up, at);
        want_mb = mb; real_size = id_size = mb << 20;
        device(s ? S->app1 : FP_APP0);
        long left = at;
        while (left >= 0 && boot() == BRIDGE) {
            ops = 0; cut_at = left; cache_off = in_fin = 0;
            int j = setjmp(power);
            if (!j) run_bridge();
            cache_off = in_fin = 0; left = j == J_CUT ? -1 : left - ops;
        }
        struct kv k[40]; uint8_t js[FP_JOURNAL_LEN];
        memcpy(k, N, sizeof N); memcpy(js, F + JOURNAL, sizeof js);
        device(up ? S->app1 : FP_APP0);
        memcpy(N, k, sizeof N); memcpy(F + JOURNAL, js, sizeof js);
        uint8_t od[0x2000]; memcpy(od, F + 0xE000, sizeof od);
        CHECK(boot() == BRIDGE);
        memset(hns, 0, sizeof hns);
        CHECK(br_core_start(&C) == ESP_OK); total++; fresh += C.next == FP_DO_FRESH;
        CHECK(C.next == FP_DO_FRESH || (S->idf && (mb == S->mb || !S->app1)));   /* else it just goes on: the settings are kept anyway */
        memcpy(F + 0xE000, od, sizeof od);     /* the same start again, not a second one */
        CHECK(play(NULL, 0) >= 0);
    }
    printf("  [%d] old firmware flashed back after a cut: %d of %d start fresh with countdown and import\n", (int)(S - FP_SRCS), fresh, total);
}

static void write_fails(void)
{
    want_mb = 4; real_size = id_size = 4 << 20;
    const struct { uint32_t sec; int times, rc; } t[] = {{0x3000, 2, -1}, {0x3000, 3, FW_FIN_RESTORED}, {0x3000, 5, FW_FIN_RESTORED},
        {0x3000, 6, FW_FIN_BROKEN}, {0x8000, 2, -1}, {0x8000, 4, FW_FIN_RESTORED}, {0x8000, 6, FW_FIN_BROKEN}, {0xE000, 1, FW_FIN_OTADATA}};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        snprintf(desc, sizeof desc, "write failure at 0x%x x %d", t[i].sec, t[i].times);
        device(FP_APP0); boot();
        bad_sector = t[i].sec; bad_times = t[i].times; fin_rc = -1;
        CHECK(once() == J_RESET && fin_rc == t[i].rc);
        if (fin_rc == FW_FIN_RESTORED)
            CHECK(t[i].sec == 0x8000 ? !memcmp(F + 0x8000, tblO, sizeof tblO) : !memcmp(F + 0x1000, F0 + 0x1000, 0x7000));
        bad_sector = 0;
        if (fin_rc != FW_FIN_BROKEN) { CHECK(boot() != BRICK && play(NULL, 0) >= 0); }
    }
    printf("  failed writes: retried, old content restored, reported: ok\n");
}

/* ESP32-SOLO-1, from a fresh start and wherever an earlier start was interrupted. Without a release for one core nothing is written
   while the old firmware is there, and a dual-core loader never gets the board; with one the migration goes on to the end. */
static void single_core(void)
{
    static uint8_t snap[sizeof F]; struct kv ns[40];
    char err[100];
    int fresh = 0, past = 0;
    for (int mb = 4; mb <= 16; mb *= 2) for (int s = 0; s < 2; s++) for (long at = 0; at < 1100; at += at < 12 ? 1 : 29) for (int old = 0; old < 2; old++) {
        snprintf(desc, sizeof desc, "single core, %d MB, app%d, cut after %ld, %s loader", mb, s, at, old ? "old" : "solo");
        want_mb = mb; real_size = id_size = mb << 20;
        loader_cores(old ? 0 : 1);           /* old: loader of a release without the record in its image */
        sim_cores = 2; rel.solo = false;
        device(s ? S->app1 : FP_APP0);
        enum who w;
        for (long left = at; (w = boot()) == BRIDGE && left > 0;) {
            ops = 0; cut_at = left - 1; cache_off = in_fin = 0;
            int j = setjmp(power);
            if (!j) run_bridge();
            cache_off = in_fin = 0; left = j == J_CUT ? 0 : left - ops;
        }
        if (w != BRIDGE) continue;           /* finished, or cut in the fatal window */
        memcpy(snap, F, sizeof F); memcpy(ns, N, sizeof N); memset(hns, 0, sizeof hns);
        int lpg = legacy_erased;
        sim_cores = 1; ops = 0; cut_at = -1; cur = NULL;
        CHECK(br_core_start(&C) == ESP_OK && C.single_core && !C.solo_ok && C.next != FP_DO_REFUSE);
        CHECK(!old || C.next != FP_DO_FINISH);
        const bool fr = C.next == FP_DO_FRESH;
        if (!fr) past++; else { fresh++; past_whole = 0; legacy_whole(); }
        CHECK(at || fr);
        int i = mb == 4 ? 0 : mb == 8 ? 1 : 2;
        CHECK(br_core_plan(&C, &rel) == FP_E_CORES && !C.solo_ok);      /* release for two cores */
        if (fr) CHECK(br_core_prechecked(&C) != ESP_OK && br_core_commit(&C) != ESP_OK && br_core_selfcopy(&C) != ESP_OK && br_core_retry(&C) != ESP_OK);
        CHECK(br_core_stage(&C, &rel, URL_APP, URL_FS, get, NULL, err, sizeof err) != ESP_OK && strstr(err, "single-core"));
        if (fr || old) {
            CHECK(br_core_finish(&C, tblT[i], newbl[i], sizeof newbl[i]) == FW_FIN_REFUSED);
            const struct fp_jrec r = {.slot = C.slot, .flash_mb = mb};
            if (old) CHECK(fw_finish(&XZG_LAYOUTS[i], &r, tblT[i], newbl[i], sizeof newbl[i]) == FW_FIN_REFUSED);
        }
        if (old) br_core_loader_blind();
        CHECK(!ops && !memcmp(snap, F, sizeof F) && !memcmp(ns, N, sizeof N) && lpg == legacy_erased);
        /* a release for one core: goes on to the end. The old loader is replaced even where it was complete already */
        loader_cores(1); rel.solo = true;
        CHECK(play(NULL, 0) >= 0);
        /* the same release on a dual-core chip: refused */
        memcpy(F, snap, sizeof F); memcpy(N, ns, sizeof N); legacy_erased = lpg;
        sim_cores = 2; ops = 0; cur = NULL; CHECK(boot() == BRIDGE && br_core_start(&C) == ESP_OK);
        CHECK(br_core_plan(&C, &rel) == FP_E_CORES && br_core_stage(&C, &rel, URL_APP, URL_FS, get, NULL, err, sizeof err) != ESP_OK && !ops);
        rel.solo = false; if (old) loader_cores(0);
        CHECK(play(NULL, 0) >= 0);           /* with its own release it goes on to the end */
    }
    CHECK(fresh > 12 && past > 12);
    /* a release that promises more than its loader is: staged, never started */
    sim_cores = 1; rel.solo = true; want_mb = 4; real_size = id_size = 4 << 20;
    for (int c = 0; c < 3; c += 2) {
        loader_cores(c); device(FP_APP0); CHECK(boot() == BRIDGE); memset(hns, 0, sizeof hns); ops = 0; cut_at = -1;
        CHECK(br_core_start(&C) == ESP_OK); cur = &C;
        CHECK(br_core_plan(&C, &rel) == FP_OK && C.solo_ok && br_core_prechecked(&C) == ESP_OK && br_core_commit(&C) == ESP_OK);
        CHECK(br_core_stage(&C, &rel, URL_APP, URL_FS, get, NULL, err, sizeof err) != ESP_OK && br_core_finish(&C, tblT[0], newbl[0], sizeof newbl[0]) == FW_FIN_REFUSED);
        CHECK(boot() == BRIDGE);
    }
    sim_cores = 2; rel.solo = false; loader_cores(1);
    printf("  single-core chip: %d starts before and %d after the point of no return; nothing written without a release for it, else to the end: ok\n", fresh, past);
}

static void refuse(void)
{
    snprintf(desc, sizeof desc, "refuse");
    real_size = id_size = 4 << 20;
    for (int i = 0; i < 3; i++) {
        device(FP_APP0); boot();
        if (i == 0) F[0x8000 + 32 * 2 + 8] ^= 1;       /* other layout */
        if (i == 1) F[0x8000 + 32 * 6 + 20] ^= 1;      /* MD5 */
        if (i == 2) memset(F + 0x8000, 0xFF, SEC);
        CHECK(br_core_start(&C) == ESP_OK && C.next == FP_DO_REFUSE);
    }
    /* a table for 8 MB on a chip whose id says less or nothing */
    source(&FP_SRCS[5]);
    for (int i = 0; i < 3; i++) {
        real_size = 8 << 20; id_size = i == 0 ? 8 << 20 : i == 1 ? 4 << 20 : 0;
        device(S->app1); chip.size = 8 << 20; run_part.address = S->app1; ops = 0;
        CHECK(br_core_start(&C) == ESP_OK && C.next == (i ? FP_DO_REFUSE : FP_DO_FRESH) && ops == 0);
    }
    /* bootloader of the old IDF build: two sectors differ; a foreign one is refused by the last step, nothing is written */
    {
        uint32_t crc;
        real_size = id_size = 16 << 20;
        device(FP_APP0); CHECK(boot() == BRIDGE && br_core_start(&C) == ESP_OK && C.lay->flash_mb == 16);
        CHECK(fw_boot_diff(newbl[2], sizeof newbl[2], &crc) == 2 && crc == fp_crc32_le(0, oldbl, sizeof oldbl));
        for (int s = 1; s < 4; s++) F[0x1000 + s * SEC] ^= 1;
        CHECK(fw_boot_diff(newbl[2], sizeof newbl[2], &crc) == 5);
        const struct fp_jrec q = {.slot = FP_APP0, .flash_mb = 16};
        ops = 0;
        CHECK(fw_finish(&XZG_LAYOUTS[2], &q, tblT[2], newbl[2], sizeof newbl[2]) == FW_FIN_REFUSED && ops == 0);
    }
    source(&FP_SRCS[0]); real_size = id_size = 4 << 20;
    /* wrong payload: nothing is written */
    device(FP_APP0); boot();
    const struct fp_jrec r = {.slot = FP_APP0, .flash_mb = 4};
    ops = 0;
    CHECK(fw_finish(&XZG_LAYOUTS[0], &r, tblT[1], newbl[0], sizeof newbl[0]) == FW_FIN_REFUSED);
    for (uint32_t o = 0; o < sizeof newbl[0]; o += 97) {   /* any flipped bit in the embedded bootloader */
        newbl[0][o] ^= 4; CHECK(fw_finish(&XZG_LAYOUTS[0], &r, tblT[0], newbl[0], sizeof newbl[0]) == FW_FIN_REFUSED); newbl[0][o] ^= 4;
    }
    CHECK(fw_bootloader_check(newbl[0], sizeof newbl[0], 4) == ESP_OK && fw_bootloader_check(newbl[0], sizeof newbl[0] - 16, 4) != ESP_OK);
    CHECK(fw_finish(&XZG_LAYOUTS[0], &r, tblT[0], newbl[1], sizeof newbl[1]) == FW_FIN_REFUSED);
    CHECK(fw_finish(&XZG_LAYOUTS[1], &r, tblT[1], newbl[0], sizeof newbl[0]) == FW_FIN_REFUSED && ops == 0);
    printf("  unknown tables and mixed payloads refused: ok\n");
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    images(0x5120, 0x12340);          /* small images, so that every op can be cut */
#ifndef FROM
#define FROM 1
    chip_is(4, 4, 0, 4, 1, "4 MB");
    chip_is(8, 8, 0, 8, 1, "8 MB");
    chip_is(16, 16, 0, 16, 1, "16 MB");
    chip_is(16, 32, 0, 16, 9, "32 MB id");
    chip_is(4, 0, 0, 4, 9, "id unreadable");
    chip_is(4, 16, 0, 4, 9, "id 16 MB, really 4 MB");
    chip_is(8, 16, 0, 8, 9, "id 16 MB, really 8 MB");
    chip_is(16, 16, 1, 4, 9, "16 MB, write protected above 4 MB");
    /* selected by the old firmware as NEW: PENDING_VERIFY while the bridge runs, a reset before the bridge confirmed itself
       goes back to the old firmware */
    start_state = 0;
    chip_is(4, 4, 0, 4, 9, "4 MB, otadata NEW");
#else
    start_state = 0;
#endif
    /* the older IDF tables; their firmware selects the bridge as NEW and uses the rollback */
    for (int i = FROM; i < FP_SRC_N; i++) {
        source(&FP_SRCS[i]);
        char d[60];
        for (int mb = S->mb; mb <= 16; mb *= 2) {
            snprintf(d, sizeof d, "%d MB table on %d MB", S->mb, mb);
            chip_is(mb, mb, 0, mb, i == 5 ? 1 : 5, d);
        }
        chip_is(16, 16, 1, S->mb, 9, "write protected above the old table");
        if (S->mb == 8) chip_is(8, 16, 0, 8, 9, "id 16 MB, really 8 MB");
        legacy_len = 0x250000;            /* reaches into the new loader area on the same flash size */
        if (S->slot_size >= legacy_len && S->app1) chip_is(S->mb, S->mb, 0, S->mb, 5, "big old firmware");
        legacy_len = 0xF0000; protect_high = 0;
        reflashed();
    }
    source(&FP_SRCS[0]);
    start_state = -1;
    after();
    loader_refused();
    reflashed();
    write_fails();
    single_core();
    refuse();
    /* the images we really embed */
    for (int i = 0; i < 3; i++) {
        static uint8_t b[FP_BOOT_MAX]; char p[64];
        snprintf(p, sizeof p, "../payload/bootloader_%dmb.bin", XZG_LAYOUTS[i].flash_mb);
        FILE *f = fopen(p, "rb"); CHECK(f); size_t n = fread(b, 1, sizeof b, f); fclose(f);
        CHECK(fw_bootloader_check(b, n, XZG_LAYOUTS[i].flash_mb) == ESP_OK);
        if (i) continue;
        CHECK((f = fopen("../payload/bootloader_4mb_solo.bin", "rb"))); n = fread(b, 1, sizeof b, f); fclose(f);
        CHECK(fw_bootloader_check(b, n, 4) == ESP_OK);
    }
    /* real sizes: largest bridge, largest loader; range checks and random cuts */
    images(FP_BRIDGE_MAX, 707776);
    for (int o = 0; o < FP_SRC_N; o++) for (int i = 0; i < 6; i++) {
        if ((4 << i / 2) < FP_SRCS[o].mb || ((i & 1) && !FP_SRCS[o].app1)) continue;
        source(&FP_SRCS[o]); start_state = o ? 0 : -1;
        real_size = id_size = (uint32_t)(want_mb = 4 << i / 2) << 20;
        snprintf(desc, sizeof desc, "[%d] real sizes, %d MB, app%d", o, want_mb, i & 1);
        device(i & 1 ? S->app1 : FP_APP0);
        static uint8_t keep[sizeof F]; memcpy(keep, F, real_size);
        CHECK(play(NULL, 0) >= 0);
        for (int t = 0; t < 25; t++) {
            long cuts[3] = {rnd() % 4500, rnd() % 4500, rnd() % 3500};
            memcpy(F, keep, real_size); memset(N, 0, sizeof N); legacy_erased = 0;
            play(cuts, 3);
        }
    }
    printf("test_bridge_flash: OK\n");
    return 0;
}
