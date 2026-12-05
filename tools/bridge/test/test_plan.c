// Host test for flash_plan.c (no ESP headers). esp_rom_crc32_le comes from IDF's own host implementation
// (components/esp_rom/linux/esp_rom_crc.c) so the otadata CRC is checked against the algorithm the bootloader uses.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "flash_plan.h"

uint32_t esp_rom_crc32_le(uint32_t crc, uint8_t const *buf, uint32_t len);
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void put32(uint8_t *b, uint32_t v) { b[0] = v; b[1] = v >> 8; b[2] = v >> 16; b[3] = v >> 24; }
static void mk_table(uint8_t *t, const uint32_t (*e)[4], int n)
{
    memset(t, 0xFF, FP_TABLE_LEN);
    for (int i = 0; i < n; i++) {
        uint8_t *p = t + 32 * i;
        p[0] = 0xAA; p[1] = 0x50; p[2] = e[i][0]; p[3] = e[i][1]; put32(p + 4, e[i][2]); put32(p + 8, e[i][3]);
        memset(p + 12, 0, 20);
    }
    t[32 * n] = 0xEB; t[32 * n + 1] = 0xEB;
}
static const uint32_t A[][4] = {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x140000},
    {0, 0x11, 0x150000, 0x140000}, {1, 0x82, 0x290000, 0x160000}, {1, 3, 0x3F0000, 0x10000}};
static const uint32_t T[][4] = {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x190000},
    {0, 0x11, 0x1A0000, 0x190000}, {1, 0x83, 0x330000, 0xB0000}, {1, 3, 0x3E0000, 0x20000}};

static void check_cover(const struct fp_plan *p)
{
    /* every image byte maps exactly once; nothing lands in the running bridge; staged stays inside scratch */
    uint32_t sum = 0;
    for (int i = 0; i < p->n_direct; i++) {
        sum += p->direct[i].len;
        uint32_t a = p->direct[i].flash_addr, z = a + p->direct[i].len;
        CHECK(a >= FP_DEST && z <= FP_DEST + FP_DEST_MAX);
        CHECK(z <= p->running_slot || a >= p->running_slot + p->bridge_extent);
    }
    for (int i = 0; i < p->n_staged; i++) {
        sum += p->staged[i].len;
        CHECK(p->staged[i].flash_addr >= FP_SCRATCH && p->staged[i].flash_addr + p->staged[i].len <= FP_SCRATCH + FP_SCRATCH_LEN);
        CHECK(FP_DEST + p->staged[i].img_off >= p->overlap_lo && FP_DEST + p->staged[i].img_off + p->staged[i].len <= p->overlap_hi);
    }
    CHECK(sum == p->image_size);
    CHECK(fp_stage_addr(p, 0) != 0 && fp_stage_addr(p, p->image_size - 1) != 0 && fp_stage_addr(p, p->image_size) == 0);
}

static void test_plans(void)
{
    const uint32_t sizes[] = {1478464, 0x190000, 0x1000, 0x50000, 0x50001};
    struct fp_plan p;
    for (int s = 0; s < 2; s++) {
        uint32_t slot = s ? FP_LEG_APP1 : FP_LEG_APP0;
        for (unsigned i = 0; i < sizeof(sizes) / 4; i++) {
            CHECK(fp_make_plan(slot, 0xBF000, sizes[i], &p) == FP_OK);
            check_cover(&p);
            if (slot == FP_LEG_APP0) { CHECK(p.n_staged == 0 && p.fallback_slot == 0); }
            else CHECK(p.fallback_slot == FP_LEG_APP0);
            /* brick windows: only table + bootloader */
            int none = 0;
            for (int k = 0; k < p.n_steps; k++) none += p.steps[k].during == FP_BOOT_NONE;
            CHECK(none == 2);
        }
        CHECK(fp_make_plan(slot, 0xBF000, 0x190001, &p) == FP_E_SIZE);
        CHECK(fp_make_plan(slot, FP_BRIDGE_MAX + 1, 1478464, &p) == FP_E_BRIDGE);
    }
    CHECK(fp_make_plan(0x1A0000, 0x1000, 0x1000, &p) == FP_E_SLOT);
    fp_make_plan(FP_LEG_APP1, FP_BRIDGE_MAX, 1478464, &p);
    CHECK(p.overlap_lo == FP_DEST && p.overlap_hi == FP_LEG_APP1 + FP_BRIDGE_MAX);
    CHECK(p.staged[0].len == 0xB0000 && p.direct[0].img_off == 0xB0000);   /* overlap == scratch size exactly */
    /* size boundaries: current 0xE3600, limit 0x100000 ok, +1 rejected; scratch never overlaps dest/journal */
    CHECK(FP_BRIDGE_MAX == 0x100000u && FP_BRIDGE_MAX - 0x50000u == FP_SCRATCH_LEN);   /* arithmetic behind the limit */
    CHECK(fp_make_plan(FP_LEG_APP1, 0xE3600, 1478464, &p) == FP_OK && p.staged[0].len == 0x94000 && p.overlap_hi - p.overlap_lo <= FP_SCRATCH_LEN);
    CHECK(fp_make_plan(FP_LEG_APP1, 0x100000, 0x190000, &p) == FP_OK && p.staged[0].len == FP_SCRATCH_LEN);
    CHECK(fp_make_plan(FP_LEG_APP1, 0x100001, 1478464, &p) == FP_E_BRIDGE);
    CHECK(fp_make_plan(FP_LEG_APP0, 0x100000, 0x190000, &p) == FP_OK && p.n_staged == 0);
    CHECK(FP_DEST + FP_DEST_MAX <= FP_SCRATCH && FP_SCRATCH + FP_SCRATCH_LEN <= FP_JOURNAL);
    for (uint32_t bs = 0x1000; bs <= 0x100000; bs += 0xFF1) {   /* every accepted size: overlap fits scratch, staged within it */
        for (int sl = 0; sl < 2; sl++) {
            uint32_t slot = sl ? FP_LEG_APP1 : FP_LEG_APP0;
            if (fp_make_plan(slot, bs, 0x190000, &p) != FP_OK) { CHECK(0); continue; }
            CHECK(p.n_staged == 0 || (p.staged[0].len <= FP_SCRATCH_LEN && p.staged[0].flash_addr == FP_SCRATCH));
        }
    }
    fp_make_plan(FP_LEG_APP1, 0xBF000, 0x40000, &p);   /* image smaller than the overlap */
    CHECK(p.n_direct == 0 && p.staged[0].len == 0x40000);
    printf("plans ok: app1 bridge stages 0x%x B, real image %u B\n", 0xB0000, 1478464);
}

static void test_table(void)
{
    uint8_t t[FP_TABLE_LEN];
    mk_table(t, A, 6); CHECK(fp_table_classify(t, sizeof t) == FP_TABLE_LEGACY_A);
    mk_table(t, T, 6); CHECK(fp_table_classify(t, sizeof t) == FP_TABLE_TARGET);
    t[0x40 + 8] ^= 1; CHECK(fp_table_classify(t, sizeof t) == FP_TABLE_UNKNOWN);
    mk_table(t, A, 6); t[0xBFF] = 0; CHECK(fp_table_classify(t, sizeof t) == FP_TABLE_UNKNOWN);
    mk_table(t, A, 5); CHECK(fp_table_classify(t, sizeof t) == FP_TABLE_UNKNOWN);
}

static void test_resume(void)
{
    for (int s = 0; s < 2; s++) {
        struct fp_plan p;
        uint32_t slot = s ? FP_LEG_APP1 : FP_LEG_APP0;
        fp_make_plan(slot, 0xBF000, 1478464, &p);
        for (int j = FP_ST_NONE; j < FP_ST_COUNT; j++) {
            for (int ok = 0; ok < 2; ok++) {
                struct fp_observed o = {FP_TABLE_LEGACY_A, 0, (uint8_t)ok, slot};
                int r = fp_resume((enum fp_state)j, &p, &o);
                if (j >= FP_ST_TABLE) CHECK(r == FP_E_STATE);
                else if (j == FP_ST_STAGING || (j >= FP_ST_STAGED && !ok)) CHECK(r == FP_ST_PRECHECKED);
                else if (j == FP_ST_COPIED) CHECK(r == FP_ST_SAFE_SET);
                else CHECK(r == j);
                CHECK(r < FP_ST_TABLE);   /* with table A nothing past the copy is ever skipped */
                o.table = FP_TABLE_UNKNOWN; CHECK(fp_resume((enum fp_state)j, &p, &o) == FP_E_TABLE);
                o.table = FP_TABLE_TARGET; o.bootloader_is_new = 0;
                r = fp_resume((enum fp_state)j, &p, &o);
                if (slot == FP_LEG_APP0 && ok) CHECK(r == FP_ST_TABLE); else CHECK(r == FP_E_STATE);
                o.bootloader_is_new = 1;
                r = fp_resume((enum fp_state)j, &p, &o);
                if (slot == FP_LEG_APP0 && ok) CHECK(r == FP_ST_BOOTLOADER); else CHECK(r == FP_E_STATE);
            }
        }
        struct fp_observed o = {FP_TABLE_LEGACY_A, 0, 1, slot ^ (FP_LEG_APP0 ^ FP_LEG_APP1)};
        CHECK(fp_resume(FP_ST_STAGED, &p, &o) == FP_E_STATE);   /* different running slot than the journal plan */
    }
}

static void test_journal(void)
{
    uint8_t sec[FP_SECTOR];
    struct fp_jrec r = {0}, last;
    memset(sec, 0xFF, sizeof sec);
    CHECK(fp_journal_scan(sec, &last) == 0 && last.state == FP_ST_NONE);
    for (int st = 1; st < FP_ST_COUNT; st++) {
        r.state = st; r.seq = st; r.running_slot = FP_LEG_APP1; r.image_size = 1478464; r.staged_crc = 0xDEADBEEF;
        fp_jrec_encode(&r, sec + (st - 1) * FP_JREC_SIZE);
        CHECK(fp_journal_scan(sec, &last) == st && last.state == (uint32_t)st && last.staged_crc == 0xDEADBEEF);
    }
    /* torn write of the next record: half written -> ignored, slot not reused */
    uint8_t tmp[FP_JREC_SIZE]; r.state = 1; fp_jrec_encode(&r, tmp);
    memcpy(sec + 8 * FP_JREC_SIZE, tmp, 12);
    CHECK(fp_journal_scan(sec, &last) == 9 && last.state == FP_ST_DONE);
}

static void test_ota(void)
{
    /* CRC vector: IDF's own esp_rom_crc32_le over ota_seq, as bootloader_common_ota_select_crc() does */
    for (uint32_t seq = 1; seq < 6; seq++) {
        uint8_t b[4]; put32(b, seq);
        CHECK(fp_crc32_le(0xFFFFFFFFu, b, 4) == esp_rom_crc32_le(0xFFFFFFFFu, b, 4));
    }
    uint8_t one[4] = {1, 0, 0, 0};
    printf("otadata crc(seq=1) = 0x%08X\n", (unsigned)esp_rom_crc32_le(0xFFFFFFFFu, one, 4));
    CHECK(esp_rom_crc32_le(0xFFFFFFFFu, one, 4) == 0x4743989Au);   /* known otadata dump of seq 1 */
    uint8_t c0[32], c1[32], o0[32], o1[32]; int ni; uint32_t seq;
    memset(c0, 0xFF, 32); memset(c1, 0xFF, 32);
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_NEW, o0, o1, &ni) == FP_OK);
    CHECK(ni == 0 && fp_ota_entry_valid(o0, &seq) && seq == 2 && !fp_ota_entry_valid(o1, NULL));
    /* legacy booted app1 (seq 2 in sector 1, seq 1 in sector 0); target app1 again -> seq 4 in sector 0 */
    memcpy(c1, o0, 32);
    put32(c0, 1); memset(c0 + 4, 0xFF, 24); put32(c0 + 28, esp_rom_crc32_le(0xFFFFFFFFu, c0, 4));
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_NEW, o0, o1, &ni) == FP_OK);
    CHECK(ni == 0 && fp_ota_entry_valid(o0, &seq) && seq == 4 && (seq - 1) % 2 == 1);
    CHECK(memcmp(o1, c1, 32) == 0 && o0[24] == 0 && o0[27] == 0);   /* fallback kept, state NEW */
    CHECK(fp_ota_build(c0, c1, 0, FP_OTA_IMG_VALID, o0, o1, &ni) == FP_OK && fp_ota_entry_valid(o0, &seq) && seq == 3);
    c0[28] ^= 1;   /* corrupt sector 0 -> active is sector 1 (seq 2) */
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_NEW, o0, o1, &ni) == FP_OK && ni == 0 && fp_ota_entry_valid(o0, &seq) && seq == 4);
}

int main(void)
{
    test_plans(); test_table(); test_resume(); test_journal(); test_ota();
    printf(fails ? "test_plan: %d FAILED\n" : "test_plan: all ok%.0d\n", fails);
    return fails != 0;
}
