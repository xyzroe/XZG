// Pure migration logic; see flash_plan.h. No ESP headers: compiled on the host by test/run.sh.
#include "flash_plan.h"
#include <string.h>

static uint32_t rd32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void wr32(uint8_t *b, uint32_t v) { b[0] = v; b[1] = v >> 8; b[2] = v >> 16; b[3] = v >> 24; }
static uint32_t up(uint32_t v) { return (v + FP_SECTOR - 1) & ~(FP_SECTOR - 1); }

const xzg_layout_t *fp_layout_mb(uint32_t mb)
{
    for (unsigned i = 0; i < sizeof XZG_LAYOUTS / sizeof XZG_LAYOUTS[0]; i++)
        if (XZG_LAYOUTS[i].flash_mb == mb) return &XZG_LAYOUTS[i];
    return NULL;
}

const xzg_layout_t *fp_layout_pick(uint32_t phys, int alias4, int alias8)
{
    if (alias4) phys = 0x400000;
    else if (alias8 && phys > 0x800000) phys = 0x800000;
    return xzg_layout_for(phys);
}

static int hit(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return a < b + m && b < a + n; }

/* The journal lies in the old coredump: behind the first sector (blanked) of the new coredump on the same flash size, and
   inside the new app0, far behind any app, on a bigger one. */
const fp_src_t FP_SRCS[FP_SRC_N] = {
    /* name                      MB idf slot      app1      fs        size      coredump  size     journal */
    {"XZG (Arduino), layout A",  4, 0, 0x140000, 0x150000, 0x290000, 0x160000, 0x3F0000, 0x10000, 0x3F0000, 0},
    {"IDF 4 MB, first table",    4, 1, 0x140000, 0x150000, 0x290000, 0x150000, 0x3E0000, 0x20000, 0x3F0000, 0},
    {"IDF 4 MB, two slots",      4, 1, 0x190000, 0x1A0000, 0x330000, 0xB0000,  0x3E0000, 0x20000, 0x3F0000, 0},
    {"IDF 4 MB, one slot (zb4mb)", 4, 1, 0x320000, 0,      0x330000, 0xB0000,  0x3E0000, 0x20000, 0x3F0000, 0},
    {"IDF 8 MB, two slots",      8, 1, 0x300000, 0x310000, 0x610000, 0x1D0000, 0x7E0000, 0x20000, 0x7F0000, 0},
    {"IDF 8 MB, two slots (zb8mb)", 8, 1, 0x390000, 0x3A0000, 0x730000, 0xB0000, 0x7E0000, 0x20000, 0x7F0000, 0},
    /* loader tables of nightly 20261223 (9fe0103): persist 512 KB / 1 MB (8/16 MB; 4 MB did not change). Only for boards without USB (docs/PARTITIONS.md) */
    {"loader table 8 MB, persist 512 KB", 8, 1, 0x5A0000, 0, 0x6F0000, 0xF0000,  0x7E0000, 0x1C000, 0x7F0000, 0x5B0000},
    {"loader table 16 MB, persist 1 MB", 16, 1, 0xCA0000, 0, 0xE70000, 0x170000, 0xFE0000, 0x1C000, 0xFF0000, 0xCB0000},
};

int fp_make_plan(const fp_src_t *src, uint32_t slot, uint32_t bridge_size, const xzg_layout_t *lay, uint32_t loader_size, struct fp_plan *p)
{
    memset(p, 0, sizeof *p);
    if (!src || (slot != FP_APP0 && (!src->app1 || slot != src->app1))) return FP_E_SLOT;
    if (!bridge_size || bridge_size > FP_BRIDGE_MAX || bridge_size > src->slot_size) return FP_E_BRIDGE;
    if (!lay || lay->flash_mb < src->mb || loader_size < FP_SECTOR || loader_size > XZG_LOADER_SIZE) return FP_E_SIZE;
    p->lay = lay;
    p->orig_slot = slot;
    p->self_copy = slot != FP_APP0;
    p->bridge_extent = up(bridge_size);
    p->w[FP_R_LOADER] = (struct fp_range){lay->loader_off, up(loader_size)};
    p->w[FP_R_CERTS] = (struct fp_range){lay->certs_off, XZG_CERTS_SIZE};
    p->w[FP_R_PERSIST] = (struct fp_range){lay->persist_off, lay->persist_size};   /* blank = the app may format it */
    p->w[FP_R_FSHEAD] = (struct fp_range){lay->webfs_off, 2 * FP_SECTOR};          /* no leftover that looks like a web FS */
    p->w[FP_R_DUMPHEAD] = (struct fp_range){lay->coredump_off, FP_SECTOR};         /* ... or like a crash dump */
    const struct fp_range keep[] = {{0, FP_APP0}, {FP_APP0, p->bridge_extent}, {src->journal, FP_JOURNAL_LEN}};
    for (int i = 0; i < FP_R_N; i++) {
        if (p->w[i].addr + p->w[i].len > (uint32_t)lay->flash_mb << 20) return FP_E_OVERLAP;
        for (unsigned k = 0; k < sizeof keep / sizeof keep[0]; k++)
            if (hit(p->w[i].addr, p->w[i].len, keep[k].addr, keep[k].len)) return FP_E_OVERLAP;
        for (int k = 0; k < i; k++)
            if (hit(p->w[i].addr, p->w[i].len, p->w[k].addr, p->w[k].len)) return FP_E_OVERLAP;
    }
    return FP_OK;
}

struct ent { uint8_t type, sub; uint32_t off, size; const char *label; };   /* label NULL: not checked */

static int tbl_match(const uint8_t *t, size_t len, const struct ent *want, int n)
{
    if (len < (size_t)(n + 1) * 32) return 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = t + i * 32;
        if (e[0] != 0xAA || e[1] != 0x50 || e[2] != want[i].type || e[3] != want[i].sub || rd32(e + 4) != want[i].off ||
            rd32(e + 8) != want[i].size || (want[i].label && strncmp((const char *)e + 12, want[i].label, 16)))
            return 0;
    }
    const uint8_t *m = t + n * 32;
    if (m[0] != 0xEB || m[1] != 0xEB) return 0;
    for (size_t i = (size_t)(n + 1) * 32; i < len; i++) if (t[i] != 0xFF) return 0;
    return 1;
}

enum fp_table_kind fp_table_classify(const uint8_t *t, size_t len, const xzg_layout_t **lay, const fp_src_t **src, int *entries)
{
    if (lay) *lay = NULL;
    if (src) *src = NULL;
    if (entries) *entries = 0;
    for (int i = 0; i < FP_SRC_N; i++) {
        const fp_src_t *o = &FP_SRCS[i];
        #define LBL(s) (o->idf ? s : NULL)
        struct ent O[8] = {{1, 2, XZG_NVS_OFF, XZG_NVS_SIZE, LBL("nvs")}, {1, 0, XZG_OTADATA_OFF, XZG_OTADATA_SIZE, LBL("otadata")},
            {0, 0x10, FP_APP0, o->slot_size, LBL("app0")}};
        int n = 3;
        if (o->app1) O[n++] = (struct ent){0, 0x11, o->app1, o->slot_size, LBL("app1")};
        if (o->ldr_off) {
            O[n++] = (struct ent){0, 0, o->ldr_off, XZG_LOADER_SIZE, XZG_PART_LOADER};
            O[n++] = (struct ent){1, XZG_SUB_PERSIST, o->ldr_off + XZG_LOADER_SIZE, o->fs_off - o->ldr_off - XZG_LOADER_SIZE, XZG_PART_PERSIST};
        }
        O[n++] = (struct ent){1, o->idf ? 0x83 : 0x82, o->fs_off, o->fs_size, LBL("littlefs")};
        O[n++] = (struct ent){1, 3, o->dump_off, o->dump_size, LBL("coredump")};
        if (o->ldr_off) O[n++] = (struct ent){1, XZG_SUB_CERTS, o->dump_off + o->dump_size, XZG_CERTS_SIZE, XZG_PART_CERTS};
        #undef LBL
        if (!tbl_match(t, len, O, n)) continue;
        if (src) *src = o;
        if (entries) *entries = n;
        return FP_TABLE_OLD;
    }
    for (unsigned i = 0; i < sizeof XZG_LAYOUTS / sizeof XZG_LAYOUTS[0]; i++) {
        const xzg_layout_t *l = &XZG_LAYOUTS[i];
        const struct ent T[] = {{1, 2, XZG_NVS_OFF, XZG_NVS_SIZE, "nvs"}, {1, 0, XZG_OTADATA_OFF, XZG_OTADATA_SIZE, "otadata"},
            {0, 0x10, XZG_APP_OFF, l->app_size, XZG_PART_APP}, {0, 0, l->loader_off, XZG_LOADER_SIZE, XZG_PART_LOADER},
            {1, XZG_SUB_PERSIST, l->persist_off, l->persist_size, XZG_PART_PERSIST},
            {1, XZG_SUB_WEBFS, l->webfs_off, l->webfs_size, XZG_PART_WEBFS},
            {1, 3, l->coredump_off, XZG_COREDUMP_SIZE, XZG_PART_COREDUMP}, {1, XZG_SUB_CERTS, l->certs_off, XZG_CERTS_SIZE, XZG_PART_CERTS}};
        const int n = sizeof T / sizeof T[0];
        if (!tbl_match(t, len, T, n)) continue;
        if (lay) *lay = l;
        if (entries) *entries = n;
        return FP_TABLE_TARGET;
    }
    return FP_TABLE_UNKNOWN;
}

enum fp_next fp_next(const struct fp_observed *o)
{
    if (o->table == FP_TABLE_UNKNOWN) return FP_DO_REFUSE;
    if (o->table == FP_TABLE_TARGET)   /* the journal is not needed here (and may be gone) */
        return o->running_slot != FP_APP0 ? FP_DO_REFUSE : o->ready ? FP_DO_FINISH : FP_DO_STAGE;
    if (o->running_slot != FP_APP0 && (!o->app1 || o->running_slot != o->app1)) return FP_DO_REFUSE;
    /* DONE with the old table: somebody flashed the old firmware back, a new migration starts */
    if (o->legacy || !o->marker || o->j_state < FP_ST_SELFCOPYING || o->j_state >= FP_ST_DONE) return FP_DO_FRESH;
    if (o->running_slot != FP_APP0) return o->j_slot == o->app1 ? FP_DO_SELFCOPY : FP_DO_FRESH;
    return o->ready ? FP_DO_FINISH : FP_DO_STAGE;
}

uint32_t fp_crc32_le(uint32_t crc, const uint8_t *b, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *b++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

void fp_jrec_encode(const struct fp_jrec *r, uint8_t o[FP_JREC_SIZE])
{
    wr32(o, FP_JREC_MAGIC); wr32(o + 4, r->state); wr32(o + 8, r->seq); wr32(o + 12, r->slot);
    wr32(o + 16, r->bridge_size); wr32(o + 20, r->flash_mb); wr32(o + 24, 0);
    wr32(o + 28, fp_crc32_le(0, o, 28));
}

int fp_journal_scan(const uint8_t *s, struct fp_jrec *last)
{
    memset(last, 0, sizeof(*last));
    int next = 0;
    for (int i = 0; i < (int)(FP_SECTOR / FP_JREC_SIZE); i++) {
        const uint8_t *r = s + i * FP_JREC_SIZE;
        int blank = 1;
        for (unsigned k = 0; k < FP_JREC_SIZE; k++) if (r[k] != 0xFF) { blank = 0; break; }
        if (blank) continue;   /* a hole must not hide what follows */
        next = i + 1;
        if (rd32(r) != FP_JREC_MAGIC || rd32(r + 28) != fp_crc32_le(0, r, 28)) continue;   /* torn, or foreign data */
        uint32_t st = rd32(r + 4);
        if (st >= FP_ST_COUNT) continue;
        *last = (struct fp_jrec){st, rd32(r + 8), rd32(r + 12), rd32(r + 16), rd32(r + 20)};
    }
    return next;
}

int fp_ota_entry_valid(const uint8_t e[FP_OTA_ENTRY_SIZE], uint32_t *seq)
{
    uint32_t s = rd32(e);
    if (s == 0xFFFFFFFFu || !s || rd32(e + 28) != fp_crc32_le(0xFFFFFFFFu, e, 4)) return 0;
    if (rd32(e + 24) == 3 || rd32(e + 24) == 4) return 0;   /* INVALID, ABORTED: not bootable */
    if (seq) *seq = s;
    return 1;
}

int fp_ota_build(const uint8_t c0[FP_OTA_ENTRY_SIZE], const uint8_t c1[FP_OTA_ENTRY_SIZE], int slot, uint32_t state,
                 uint8_t out[FP_OTA_ENTRY_SIZE], int *idx)
{
    if (slot != 0 && slot != 1) return FP_E_SLOT;
    uint32_t s0 = 0, s1 = 0;
    int v0 = fp_ota_entry_valid(c0, &s0), v1 = fp_ota_entry_valid(c1, &s1);
    int act = v1 && (!v0 || s1 > s0) ? 1 : v0 ? 0 : -1;
    uint32_t max = act < 0 ? 0 : act ? s1 : s0;
    if (act >= 0 && (max - 1) % 2 == (uint32_t)slot && rd32((act ? c1 : c0) + 24) == state) return 0;
    uint32_t seq = max + 1;
    if ((seq - 1) % 2 != (uint32_t)slot) seq++;
    if (seq < max || seq >= 0xFFFFFFF0u) return FP_E_SLOT;
    memset(out, 0xFF, FP_OTA_ENTRY_SIZE);
    wr32(out, seq);
    wr32(out + 24, state);
    wr32(out + 28, fp_crc32_le(0xFFFFFFFFu, out, 4));
    *idx = act == 0;
    return 1;
}
