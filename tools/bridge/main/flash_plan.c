// Pure migration plan logic; see flash_plan.h. No ESP headers: compiled on the host by test/run.sh.
#include "flash_plan.h"
#include <string.h>

static uint32_t rd32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void wr32(uint8_t *b, uint32_t v) { b[0] = v; b[1] = v >> 8; b[2] = v >> 16; b[3] = v >> 24; }
static uint32_t up(uint32_t v) { return (v + FP_SECTOR - 1) & ~(FP_SECTOR - 1); }

int fp_make_plan(uint32_t slot, uint32_t bridge_size, uint32_t image_size, struct fp_plan *p)
{
    memset(p, 0, sizeof(*p));
    if (slot != FP_LEG_APP0 && slot != FP_LEG_APP1) return FP_E_SLOT;
    if (bridge_size == 0 || bridge_size > FP_BRIDGE_MAX) return FP_E_BRIDGE;
    if (image_size < 0x100 || image_size > FP_DEST_MAX) return FP_E_SIZE;
    p->orig_slot = slot;
    p->self_copy = slot == FP_LEG_APP1;
    slot = FP_LEG_APP0;                     /* staging always runs from app0 (app1 bridge copies itself there first) */
    p->running_slot = slot;
    p->bridge_extent = up(bridge_size);
    p->image_size = image_size;
    if (p->bridge_extent > FP_LEG_SLOT_SIZE || FP_LEG_APP0 + p->bridge_extent > FP_DEST) return FP_E_BRIDGE;
    p->fallback_slot = 0;                   /* app0 bridge: staging destroys legacy app1; app1 bridge: self-copy destroyed app0 */
    uint32_t d_lo = FP_DEST, d_hi = FP_DEST + up(image_size), b_lo = slot, b_hi = slot + p->bridge_extent;
    uint32_t lo = d_lo > b_lo ? d_lo : b_lo, hi = d_hi < b_hi ? d_hi : b_hi;
    if (lo < hi) { p->overlap_lo = lo; p->overlap_hi = hi; } else { p->overlap_lo = p->overlap_hi = 0; }
    uint32_t ov = p->overlap_hi - p->overlap_lo;
    if (ov > FP_SCRATCH_LEN) return FP_E_SCRATCH;
    if (ov == 0) {
        p->direct[p->n_direct++] = (struct fp_range){0, image_size, FP_DEST};
    } else {
        uint32_t o_lo = p->overlap_lo - FP_DEST, o_hi = p->overlap_hi - FP_DEST;
        if (o_hi > image_size) o_hi = image_size;
        if (o_lo > 0) p->direct[p->n_direct++] = (struct fp_range){0, o_lo, FP_DEST};
        p->staged[p->n_staged++] = (struct fp_range){o_lo, o_hi - o_lo, FP_SCRATCH};
        if (o_hi < image_size) p->direct[p->n_direct++] = (struct fp_range){o_hi, image_size - o_hi, FP_DEST + o_hi};
    }
    /* scratch and dest must never overlap; journal outside both */
    if (FP_DEST + FP_DEST_MAX > FP_SCRATCH || FP_SCRATCH + FP_SCRATCH_LEN > FP_JOURNAL) return FP_E_SCRATCH;
    enum fp_boot keep = FP_BOOT_BRIDGE;
    enum fp_boot fin = p->fallback_slot ? FP_BOOT_LEGACY : FP_BOOT_BRIDGE;   /* who boots while the finisher runs */
    /* after the table: app0 bridge -> new app0 0x10000 still holds the bridge; app1 bridge -> new app0 holds legacy */
    enum fp_boot after_tbl = p->fallback_slot ? FP_BOOT_LEGACY : FP_BOOT_BRIDGE;
    const struct fp_step s[] = {
        {FP_ST_PRECHECKED, keep, keep, 0},
        {FP_ST_SELFCOPYING, keep, keep, 0},   /* otadata still -> app1 bridge during the copy */
        {FP_ST_SELFCOPIED, keep, keep, 0},    /* afterwards otadata -> app0 (= bridge copy) */
        {FP_ST_STAGING, keep, keep, 0},
        {FP_ST_STAGED, keep, keep, 0},
        {FP_ST_SAFE_SET, keep, fin, 0},
        {FP_ST_COPIED, fin, fin, 1},
        {FP_ST_TABLE, FP_BOOT_NONE, after_tbl, 1},
        {FP_ST_BOOTLOADER, FP_BOOT_NONE, after_tbl, 1},
        {FP_ST_DONE, FP_BOOT_FINAL_OR_PREV, FP_BOOT_FINAL_OR_PREV, 1},
    };
    for (unsigned i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
        if (!p->self_copy && (s[i].done == FP_ST_SELFCOPYING || s[i].done == FP_ST_SELFCOPIED)) continue;
        p->steps[p->n_steps++] = s[i];
    }
    return FP_OK;
}

uint32_t fp_stage_addr(const struct fp_plan *p, uint32_t off)
{
    for (int i = 0; i < p->n_staged; i++)
        if (off >= p->staged[i].img_off && off < p->staged[i].img_off + p->staged[i].len)
            return p->staged[i].flash_addr + (off - p->staged[i].img_off);
    for (int i = 0; i < p->n_direct; i++)
        if (off >= p->direct[i].img_off && off < p->direct[i].img_off + p->direct[i].len)
            return p->direct[i].flash_addr + (off - p->direct[i].img_off);
    return 0;
}

/* type, subtype, offset, size */
static const uint32_t TBL_A[][4] = {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x140000},
    {0, 0x11, 0x150000, 0x140000}, {1, 0x82, 0x290000, 0x160000}, {1, 3, 0x3F0000, 0x10000}};
static const uint32_t TBL_T[][4] = {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x190000},
    {0, 0x11, 0x1A0000, 0x190000}, {1, 0x83, 0x330000, 0xB0000}, {1, 3, 0x3E0000, 0x20000}};

static int tbl_match(const uint8_t *t, size_t len, const uint32_t (*want)[4], int n)
{
    if (len < (size_t)(n + 1) * 32) return 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = t + i * 32;
        if (e[0] != 0xAA || e[1] != 0x50 || e[2] != want[i][0] || e[3] != want[i][1] || rd32(e + 4) != want[i][2] ||
            rd32(e + 8) != want[i][3])
            return 0;
    }
    const uint8_t *m = t + n * 32;
    if (m[0] != 0xEB || m[1] != 0xEB) return 0;
    for (size_t i = (size_t)(n + 2) * 32; i < len; i++) if (t[i] != 0xFF) return 0;
    return 1;
}

enum fp_table_kind fp_table_classify(const uint8_t *t, size_t len)
{
    if (tbl_match(t, len, TBL_A, 6)) return FP_TABLE_LEGACY_A;
    if (tbl_match(t, len, TBL_T, 6)) return FP_TABLE_TARGET;
    return FP_TABLE_UNKNOWN;
}

int fp_resume(enum fp_state j, const struct fp_plan *p, const struct fp_observed *o)
{
    if (j >= FP_ST_COUNT) return FP_E_STATE;
    if (o->table == FP_TABLE_UNKNOWN) return FP_E_TABLE;          /* never write anything on an unknown layout */
    if (o->table == FP_TABLE_TARGET) {
        /* flash truth wins over the journal. Only reachable with a live bridge when it ran from app0 (new app0 = it) */
        if (o->running_slot != FP_LEG_APP0 || p->fallback_slot) return FP_E_STATE;
        if (!o->staged_crc_ok) return FP_E_STATE;                 /* final image gone: needs USB/manual path */
        return o->bootloader_is_new ? FP_ST_BOOTLOADER : FP_ST_TABLE;
    }
    /* legacy table A still active: everything up to and incl. the copy is repeatable */
    if (j >= FP_ST_TABLE) return FP_E_STATE;                       /* journal says table written but it is not: corrupt */
    if (!p->self_copy && (j == FP_ST_SELFCOPYING || j == FP_ST_SELFCOPIED)) return FP_E_STATE;
    if (p->self_copy) {
        if (j <= FP_ST_PRECHECKED) return o->running_slot == FP_LEG_APP1 ? (int)j : FP_E_STATE;
        if (o->running_slot == FP_LEG_APP1) {
            /* otadata is switched only after SELFCOPIED: app1 still runs while j is SELFCOPYING/SELFCOPIED */
            if (j > FP_ST_SELFCOPIED) return FP_E_STATE;
            return j == FP_ST_SELFCOPIED && o->selfcopy_ok ? FP_ST_SELFCOPIED : FP_ST_PRECHECKED;   /* mid-copy: redo */
        }
        if (o->running_slot != FP_LEG_APP0 || j == FP_ST_SELFCOPYING) return FP_E_STATE;
        if (j == FP_ST_SELFCOPIED) return FP_ST_SELFCOPIED;           /* running copy in app0: stage next */
        if (j == FP_ST_STAGING || (j >= FP_ST_STAGED && !o->staged_crc_ok)) return FP_ST_SELFCOPIED;
        if (j == FP_ST_COPIED) return FP_ST_SAFE_SET;
        return (int)j;
    }
    if (o->running_slot != p->running_slot) return FP_E_STATE;
    if (j == FP_ST_STAGING) return FP_ST_PRECHECKED;               /* restart the stream from offset 0 */
    if (j >= FP_ST_STAGED && !o->staged_crc_ok) return FP_ST_PRECHECKED;
    if (j == FP_ST_COPIED) return FP_ST_SAFE_SET;                  /* copy verified, but redo is cheap: re-enter finisher */
    return (int)j;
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
    wr32(o, FP_JREC_MAGIC); wr32(o + 4, r->state); wr32(o + 8, r->seq); wr32(o + 12, r->running_slot);
    wr32(o + 16, r->image_size); wr32(o + 20, r->staged_crc); wr32(o + 24, r->reserved[0]);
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
        if (blank) break;
        next = i + 1;
        if (rd32(r) != FP_JREC_MAGIC || rd32(r + 28) != fp_crc32_le(0, r, 28)) continue;   /* torn write */
        uint32_t st = rd32(r + 4);
        if (st >= FP_ST_COUNT) continue;
        last->state = st; last->seq = rd32(r + 8); last->running_slot = rd32(r + 12);
        last->image_size = rd32(r + 16); last->staged_crc = rd32(r + 20); last->reserved[0] = rd32(r + 24);
    }
    return next;
}

int fp_ota_entry_valid(const uint8_t e[FP_OTA_ENTRY_SIZE], uint32_t *seq)
{
    uint32_t s = rd32(e);
    if (s == 0xFFFFFFFFu || rd32(e + 28) != fp_crc32_le(0xFFFFFFFFu, e, 4)) return 0;
    if (seq) *seq = s;
    return 1;
}

static void ota_entry(uint8_t *o, uint32_t seq, uint32_t state)
{
    memset(o, 0xFF, FP_OTA_ENTRY_SIZE);
    wr32(o, seq);
    wr32(o + 24, state);
    wr32(o + 28, fp_crc32_le(0xFFFFFFFFu, o, 4));
}

int fp_ota_build(const uint8_t c0[FP_OTA_ENTRY_SIZE], const uint8_t c1[FP_OTA_ENTRY_SIZE], int slot, uint32_t state,
                 uint8_t o0[FP_OTA_ENTRY_SIZE], uint8_t o1[FP_OTA_ENTRY_SIZE], int *new_idx)
{
    if (slot != 0 && slot != 1) return FP_E_STATE;
    uint32_t s0 = 0, s1 = 0;
    int v0 = fp_ota_entry_valid(c0, &s0), v1 = fp_ota_entry_valid(c1, &s1);
    uint32_t max = 0; int act = -1;
    if (v0) { max = s0; act = 0; }
    if (v1 && (!v0 || s1 > s0)) { max = s1; act = 1; }
    uint32_t seq = max + 1;
    if ((seq - 1) % 2 != (uint32_t)slot) seq++;
    if (seq >= 0xFFFFFFF0u) return FP_E_STATE;
    int ni = act == 0 ? 1 : 0;             /* like IDF: the new entry goes to the inactive sector */
    uint8_t *nw = ni ? o1 : o0, *keep = ni ? o0 : o1;
    ota_entry(nw, seq, state);
    if (act >= 0) memcpy(keep, act ? c1 : c0, FP_OTA_ENTRY_SIZE);   /* previous selection = rollback fallback */
    else memset(keep, 0xFF, FP_OTA_ENTRY_SIZE);
    *new_idx = ni;
    return FP_OK;
}
