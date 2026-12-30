// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/radio_ops_test tools/test/radio_ops_test.c && /tmp/radio_ops_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "radio_ops_logic.h"

int main(void)
{
    uint8_t le[8];
    char h[17];
    assert(ro_ieee_parse("00124b0012345678", le) && le[0] == 0x78 && le[7] == 0x00 && le[5] == 0x4b && le[6] == 0x12);
    ro_ieee_fmt(le, h);
    assert(!strcmp(h, "00124b0012345678"));
    assert(ro_ieee_parse("00:12:4B:00:12:34:56:78", le));
    assert(!ro_ieee_parse("00124b001234567", le) && !ro_ieee_parse("00124b00123456789", le) && !ro_ieee_parse("00124b001234567g", le) && !ro_ieee_parse(NULL, le));
    assert(ro_ieee_parse("0000000000000000", le) && ro_ieee_blank(le));
    assert(ro_ieee_parse("ffffffffffffffff", le) && ro_ieee_blank(le));

    assert(ro_level_parse(NULL) == 0 && ro_level_parse("full") == 0 && ro_level_parse("quick") == 1 && ro_level_parse("x") == -1);

    ro_ieee_req_t r;
    ro_ieee_body_t b = {"00124b0012345678", "nv", "IEEE", NULL, NULL};
    assert(!ro_ieee_check(&b, &r) && r.method == RO_M_NV);
    b.confirm = "ieee";
    assert(!strcmp(ro_ieee_check(&b, &r), "confirm_required"));
    b.confirm = "IEEE";
    b.method = "x";
    assert(!strcmp(ro_ieee_check(&b, &r), "bad_param:method"));
    b.method = "nv";
    b.ieee = "0000000000000000";
    assert(!strcmp(ro_ieee_check(&b, &r), "bad_param:ieee"));
    ro_ieee_body_t c = {NULL, "clear", "IEEE", NULL, NULL};
    assert(!ro_ieee_check(&c, &r) && r.method == RO_M_CLEAR);
    // write-once / CCFG: address typed twice + second word
    ro_ieee_body_t m = {"00124b0012345678", "mfg", "IEEE", "00124b0012345678", "PERMANENT"};
    assert(!ro_ieee_check(&m, &r) && r.method == RO_M_MFG);
    m.again = "00124b0012345679";
    assert(ro_ieee_check(&m, &r));
    m.again = "00124b0012345678";
    m.confirm2 = "CCFG";
    assert(ro_ieee_check(&m, &r));
    ro_ieee_body_t cc = {"00124b0012345678", "ccfg", "IEEE", "00124b0012345678", "CCFG"};
    assert(!ro_ieee_check(&cc, &r) && r.method == RO_M_CCFG);
    cc.again = NULL;
    assert(ro_ieee_check(&cc, &r));

    ro_status_t s = {.id = 3, .uart = 1, .progress = 40, .op = RO_OP_ERASE, .state = RO_RUNNING};
    strcpy(s.step, "erasing");
    char o[220];
    assert(ro_status_fmt(o, sizeof(o), &s));
    assert(!strcmp(o, "{\"id\":3,\"uart\":1,\"op\":\"erase\",\"state\":\"running\",\"progress\":40,\"step\":\"erasing\",\"error\":null,\"restart\":false}"));
    s.state = RO_ERROR;
    strcpy(s.error, "unsupported");
    ro_status_fmt(o, sizeof(o), &s);
    assert(strstr(o, "\"error\":\"unsupported\""));
    assert(!ro_status_fmt(o, 10, &s));
    { // TI source: factory / CCFG from a CCFG read, own override, else unknown
        uint8_t act[8] = {1, 2, 3, 4, 5, 6, 7, 8}, fac[8] = {9, 9, 9, 9, 9, 9, 9, 9}, ff[8], own[8];
        memset(ff, 0xFF, 8);
        memcpy(own, act, 8);
        assert(!ro_ti_source(act, NULL, NULL, NULL));
        assert(!strcmp(ro_ti_source(act, NULL, NULL, own), "nv"));
        assert(!strcmp(ro_ti_source(act, act, ff, NULL), "factory"));
        assert(!strcmp(ro_ti_source(act, fac, act, NULL), "ccfg"));
        assert(!strcmp(ro_ti_source(act, fac, ff, NULL), "nv"));
        assert(!ro_ti_source(ff, fac, ff, own));
    }
    // backup / restore buffer
    assert(!strcmp(ro_op_name(RO_OP_BACKUP), "backup") && !strcmp(ro_op_name(RO_OP_RESTORE), "restore"));
    ro_buf_t bf = {0};
    assert(!ro_buf_add(&bf, "{\"a\":1}", 7) && bf.n == 7 && bf.cap == 4096);
    static char big[RO_BK_MAX];
    memset(big, 'x', sizeof(big));
    assert(ro_buf_add(&bf, big, RO_BK_MAX - 6) == -1 && bf.n == 7); // would exceed 64 KB: refused, nothing appended
    assert(!ro_buf_add(&bf, big, RO_BK_MAX - 7) && bf.n == RO_BK_MAX && bf.cap == RO_BK_MAX);
    assert(ro_buf_add(&bf, "x", 1) == -1);
    ro_rd_t rd = {.b = &bf};
    char c4[4];
    assert(ro_rd(&rd, c4, 4) == 4 && !memcmp(c4, "{\"a\"", 4));
    size_t tot = 4;
    int k;
    while ((k = ro_rd(&rd, big, 1000)) > 0) { tot += (size_t)k; }
    assert(k == 0 && tot == RO_BK_MAX);
    ro_buf_free(&bf);
    assert(!bf.d && !bf.n && !bf.cap);
    assert(!ro_upload_len_ok(0) && ro_upload_len_ok(1) && ro_upload_len_ok(RO_BK_MAX) && !ro_upload_len_ok(RO_BK_MAX + 1));
    char nm[64];
    ro_bk_name(nm, sizeof(nm), 0, NULL);
    assert(!strcmp(nm, "xzg-backup-uart1.json"));
    ro_bk_name(nm, sizeof(nm), 1, "00124b0012345678");
    assert(!strcmp(nm, "xzg-backup-uart2-00124b0012345678.json"));
    ro_status_t st = {.id = 4, .uart = 1, .op = RO_OP_RESTORE, .state = RO_ERROR, .error = "mismatch"};
    char sb[220];
    assert(ro_status_fmt(sb, sizeof(sb), &st) && strstr(sb, "\"op\":\"restore\"") && strstr(sb, "\"error\":\"mismatch\""));

    puts("radio_ops_test: ok");
    return 0;
}
