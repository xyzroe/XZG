// Host test for flash_plan.c (no ESP headers). esp_rom_crc32_le comes from IDF's own host implementation
// (components/esp_rom/linux/esp_rom_crc.c) so the otadata CRC is checked against the algorithm the bootloader uses.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "flash_plan.h"

#define N_LAY 3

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
static void test_plans(void)
{
    struct fp_plan p;
    for (int o = 0; o < FP_SRC_N; o++) for (int i = 0; i < N_LAY; i++) {
        const xzg_layout_t *l = &XZG_LAYOUTS[i];
        const fp_src_t *S = &FP_SRCS[o];
        /* the journal is in the old coredump, in no app slot, and in the way of nothing that is written; the bridge in app1
           does not reach it */
        CHECK(S->journal >= S->dump_off && S->journal + FP_JOURNAL_LEN <= S->dump_off + S->dump_size);
        CHECK(!S->app1 || (S->app1 >= FP_APP0 + FP_BRIDGE_MAX && S->app1 + S->slot_size <= S->fs_off && S->slot_size >= FP_BRIDGE_MAX));
        if (l->flash_mb < S->mb) { CHECK(fp_make_plan(S, FP_APP0, 0xE0000, l, 700000, &p) == FP_E_SIZE); continue; }
        if (l->flash_mb > S->mb) CHECK(l->loader_off >= (uint32_t)S->mb << 20);   /* everything new lies above the old table */
        for (int s = 0; s < (S->app1 ? 2 : 1); s++) {
            uint32_t slot = s ? S->app1 : FP_APP0;
            for (uint32_t b = 0x1000; b <= FP_BRIDGE_MAX; b += 0xFF1) CHECK(fp_make_plan(S, slot, b, l, XZG_LOADER_SIZE, &p) == FP_OK);
            CHECK(fp_make_plan(S, slot, 0xE3601, l, 680001, &p) == FP_OK && p.bridge_extent == 0xE4000 && p.self_copy == s && p.orig_slot == slot);
            CHECK(p.w[FP_R_LOADER].addr == l->loader_off && p.w[FP_R_LOADER].len == 0xA7000);
            CHECK(p.w[FP_R_PERSIST].addr == l->persist_off && p.w[FP_R_PERSIST].len == l->persist_size);
            CHECK(fp_make_plan(S, slot, FP_BRIDGE_MAX, l, XZG_LOADER_SIZE, &p) == FP_OK);
            CHECK(fp_make_plan(S, slot, FP_BRIDGE_MAX + 1, l, 700000, &p) == FP_E_BRIDGE && fp_make_plan(S, slot, 0, l, 700000, &p) == FP_E_BRIDGE);
            CHECK(fp_make_plan(S, slot, 0xE0000, l, XZG_LOADER_SIZE + 1, &p) == FP_E_SIZE && fp_make_plan(S, slot, 0xE0000, l, 0, &p) == FP_E_SIZE);
        }
        CHECK(fp_make_plan(S, 0x20000, 0xE0000, l, 700000, &p) == FP_E_SLOT);
    }
    const fp_src_t *S = &FP_SRCS[0];
    CHECK(fp_make_plan(NULL, FP_APP0, 0xE0000, &XZG_LAYOUTS[0], 700000, &p) == FP_E_SLOT);
    CHECK(fp_make_plan(&FP_SRCS[3], 0, 0xE0000, &XZG_LAYOUTS[0], 700000, &p) == FP_E_SLOT);   /* no app1 */
    CHECK(fp_make_plan(S, FP_APP0, 0xE0000, NULL, 700000, &p) == FP_E_SIZE);
    /* overlaps are found: loader inside the bridge, area over the journal, area beyond the flash */
    xzg_layout_t x = XZG_LAYOUTS[0];
    x.loader_off = 0xF0000; CHECK(fp_make_plan(S, FP_APP0, 0xE4000, &x, 700000, &p) == FP_E_OVERLAP);
    x = XZG_LAYOUTS[0]; x.persist_size = 0x110000; CHECK(fp_make_plan(S, FP_APP0, 0xE4000, &x, 700000, &p) == FP_E_OVERLAP);
    x = XZG_LAYOUTS[2]; x.flash_mb = 8; CHECK(fp_make_plan(S, FP_APP0, 0xE4000, &x, 700000, &p) == FP_E_OVERLAP);
}

static void test_layout(void)
{
    const struct { uint32_t phys; int a4, a8, mb; } t[] = {{0, 0, 0, 4}, {0x400000, 0, 0, 4}, {0x800000, 0, 0, 8}, {0x1000000, 0, 0, 16},
        {0x2000000, 0, 0, 16}, {0x800000, 1, 0, 4}, {0x1000000, 1, 0, 4}, {0x1000000, 0, 1, 8}, {0x1000000, 1, 1, 4}, {0x200000, 0, 0, 4}};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) CHECK(fp_layout_pick(t[i].phys, t[i].a4, t[i].a8)->flash_mb == t[i].mb);
    CHECK(fp_layout_mb(16)->loader_off == 0x9B0000 && !fp_layout_mb(0) && !fp_layout_mb(32));
}

static int load(const char *name, uint8_t *t)
{
    FILE *f = fopen(name, "rb");
    int ok = f && fread(t, 1, FP_TABLE_LEN, f) == FP_TABLE_LEN;
    if (f) fclose(f);
    return ok;
}
static void test_table(void)
{
    static const uint32_t A[][4] = {{1, 2, 0x9000, 0x5000}, {1, 0, 0xE000, 0x2000}, {0, 0x10, 0x10000, 0x140000},
        {0, 0x11, 0x150000, 0x140000}, {1, 0x82, 0x290000, 0x160000}, {1, 3, 0x3F0000, 0x10000}};
    uint8_t t[FP_TABLE_LEN]; const xzg_layout_t *l; const fp_src_t *src; int n;
    mk_table(t, A, 6); CHECK(fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_OLD && !l && src == &FP_SRCS[0] && n == 6);
    t[0xBFF] = 0; CHECK(fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_UNKNOWN);
    mk_table(t, A, 5); CHECK(fp_table_classify(t, sizeof t, NULL, NULL, NULL) == FP_TABLE_UNKNOWN);
    /* tables of the older IDF versions, built by gen_esp32part.py from the CSVs in the git history (fixtures/ptable_*.bin) */
    static const char *const old[] = {"db56cf4_4mb", "4fa1d3a_4mb", "4fa1d3a_4mb_zb", "4fa1d3a_8mb", "4fa1d3a_8mb_esp32_zb"};
    for (int i = 0; i < 5; i++) {
        char p[64];
        snprintf(p, sizeof p, "fixtures/ptable_%s.bin", old[i]);
        CHECK(load(p, t) && fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_OLD && !l && src == &FP_SRCS[i + 1] && n == (i == 2 ? 5 : 6));
        for (int e = 0; e < n; e++) for (int b = 0; b < 13; b++) {   /* any other value anywhere: unknown */
            t[e * 32 + b] ^= 1; CHECK(fp_table_classify(t, sizeof t, &l, &src, NULL) == FP_TABLE_UNKNOWN && !src); t[e * 32 + b] ^= 1;
        }
    }
    /* loader tables of nightly 20261223 (9fe0103, persist 512 KB / 1 MB): migrated by the bridge like an old table */
    static const char *const ldr[] = {"9fe0103_8mb", "9fe0103_16mb"};
    for (int i = 0; i < 2; i++) {
        char p[64];
        snprintf(p, sizeof p, "fixtures/ptable_%s.bin", ldr[i]);
        CHECK(load(p, t) && fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_OLD && !l && src == &FP_SRCS[6 + i] && n == 8 &&
              src->ldr_off && src->mb == (i ? 16 : 8));
        for (int e = 0; e < n; e++) { t[e * 32 + 8] ^= 1; CHECK(fp_table_classify(t, sizeof t, &l, &src, NULL) == FP_TABLE_UNKNOWN); t[e * 32 + 8] ^= 1; }
        struct fp_plan pl;   /* the bridge in app0 and every new area: no overlap, journal outside */
        const fp_src_t *s = &FP_SRCS[6 + i];
        CHECK(fp_make_plan(s, FP_APP0, 0xE4000, fp_layout_mb(s->mb), 700000, &pl) == FP_OK);
    }
    for (int i = 0; i < N_LAY; i++) {   /* the embedded tables, built by IDF from partitions_*mb.csv */
        char p[64];
        snprintf(p, sizeof p, "../payload/partitions_%dmb.bin", XZG_LAYOUTS[i].flash_mb);
        CHECK(load(p, t) && fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_TARGET && l->flash_mb == XZG_LAYOUTS[i].flash_mb && n == 8);
        t[3 * 32 + 8] ^= 1; CHECK(fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_UNKNOWN); t[3 * 32 + 8] ^= 1;
        t[4 * 32 + 12] = 'x'; CHECK(fp_table_classify(t, sizeof t, &l, &src, &n) == FP_TABLE_UNKNOWN);   /* label */
    }
}

static void test_next(void)
{
    for (uint32_t j = 0; j < FP_ST_COUNT; j++)
        for (int m = 0; m < 2; m++) for (int rdy = 0; rdy < 2; rdy++) for (int js = 0; js < 2; js++) {
            const uint32_t a1 = 0x3A0000;
            struct fp_observed o = {FP_TABLE_UNKNOWN, FP_APP0, a1, j, js ? a1 : FP_APP0, m, 0, rdy};
            CHECK(fp_next(&o) == FP_DO_REFUSE);
            o.table = FP_TABLE_TARGET;
            CHECK(fp_next(&o) == (rdy ? FP_DO_FINISH : FP_DO_STAGE));
            o.running_slot = 0x230000; CHECK(fp_next(&o) == FP_DO_REFUSE);
            o.table = FP_TABLE_OLD; CHECK(fp_next(&o) == FP_DO_REFUSE);
            int mid = m && j >= FP_ST_SELFCOPYING && j < FP_ST_DONE;
            o.running_slot = FP_APP0; CHECK(fp_next(&o) == (!mid ? FP_DO_FRESH : rdy ? FP_DO_FINISH : FP_DO_STAGE));
            o.running_slot = a1; CHECK(fp_next(&o) == (mid && js ? FP_DO_SELFCOPY : FP_DO_FRESH));
            o.app1 = 0; CHECK(fp_next(&o) == FP_DO_REFUSE); o.app1 = a1;
            o.legacy = 1; CHECK(fp_next(&o) == FP_DO_FRESH);   /* the old firmware is whole: always ask again */
        }
}

static void test_journal(void)
{
    uint8_t sec[FP_SECTOR], tmp[FP_JREC_SIZE];
    struct fp_jrec last;
    memset(sec, 0xFF, sizeof sec);
    CHECK(fp_journal_scan(sec, &last) == 0 && last.state == FP_ST_NONE);
    for (uint32_t st = 1; st < FP_ST_COUNT; st++) {
        const struct fp_jrec r = {st, st, 0x150000, 931840, 16};
        fp_jrec_encode(&r, sec + (st - 1) * FP_JREC_SIZE);
        CHECK(fp_journal_scan(sec, &last) == (int)st && !memcmp(&last, &r, sizeof r));
    }
    /* torn record: ignored, its place is not reused; a record behind a hole counts */
    const struct fp_jrec r = {1, 9, FP_APP0, 1, 4};
    fp_jrec_encode(&r, tmp);
    memcpy(sec + (FP_ST_COUNT - 1) * FP_JREC_SIZE, tmp, 12);
    CHECK(fp_journal_scan(sec, &last) == FP_ST_COUNT && last.state == FP_ST_DONE);
    memcpy(sec + 20 * FP_JREC_SIZE, tmp, sizeof tmp);
    CHECK(fp_journal_scan(sec, &last) == 21 && last.state == 1);
    memset(sec, 0x5A, sizeof sec);   /* a crash dump of the old firmware */
    CHECK(fp_journal_scan(sec, &last) == (int)(FP_SECTOR / FP_JREC_SIZE) && last.state == FP_ST_NONE);
}

static void test_ota(void)
{
    /* CRC vector: IDF's own esp_rom_crc32_le over ota_seq, as bootloader_common_ota_select_crc() does */
    for (uint32_t seq = 1; seq < 6; seq++) {
        uint8_t b[4]; put32(b, seq);
        CHECK(fp_crc32_le(0xFFFFFFFFu, b, 4) == esp_rom_crc32_le(0xFFFFFFFFu, b, 4));
    }
    uint8_t one[4] = {1, 0, 0, 0};
    CHECK(esp_rom_crc32_le(0xFFFFFFFFu, one, 4) == 0x4743989Au);   /* known otadata dump of seq 1 */
    uint8_t c0[32], c1[32], o[32]; int i; uint32_t seq;
    memset(c0, 0xFF, 32); memset(c1, 0xFF, 32);
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_VALID, o, &i) == 1 && i == 0 && fp_ota_entry_valid(o, &seq) && seq == 2);
    memcpy(c0, o, 32);
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_VALID, o, &i) == 0);                         /* selected already */
    CHECK(fp_ota_build(c0, c1, 0, FP_OTA_IMG_VALID, o, &i) == 1 && i == 1 && fp_ota_entry_valid(o, &seq) && seq == 3);
    memcpy(c1, o, 32);
    CHECK(fp_ota_build(c0, c1, 1, FP_OTA_IMG_VALID, o, &i) == 1 && i == 0 && fp_ota_entry_valid(o, &seq) && seq == 4);
    put32(c1 + 24, 0xFFFFFFFFu);   /* state UNDEFINED as Arduino leaves it: rewritten as VALID */
    CHECK(fp_ota_build(c0, c1, 0, FP_OTA_IMG_VALID, o, &i) == 1 && fp_ota_entry_valid(o, &seq) && seq == 5);
    c1[28] ^= 1;                   /* damaged: sector 0 (seq 2) is active, the damaged one is replaced */
    CHECK(fp_ota_build(c0, c1, 0, FP_OTA_IMG_VALID, o, &i) == 1 && i == 1 && fp_ota_entry_valid(o, &seq) && seq == 3);
    CHECK(fp_ota_build(c0, c1, 2, FP_OTA_IMG_VALID, o, &i) < 0);
}

int main(void)
{
    test_plans(); test_layout(); test_table(); test_next(); test_journal(); test_ota();
    printf(fails ? "test_plan: %d FAILED\n" : "test_plan: all ok%.0d\n", fails);
    return fails != 0;
}
