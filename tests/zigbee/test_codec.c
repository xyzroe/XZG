// Host unit tests: MT frame codec + ZCL codec. Build: make -C tests/zigbee test
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "mt.h"
#include "zb_zclf.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static mt_frame_t last; static int nframes;
static void on_frame(const mt_frame_t *f, void *arg) { (void)arg; last = *f; nframes++; }

static void test_mt(void)
{
    uint8_t out[64];
    // SYS_PING: FE 00 21 01 20
    size_t n = mt_encode(MT_SYS_PING, NULL, 0, out, sizeof(out));
    CHECK(n == 5 && out[0] == 0xFE && out[1] == 0 && out[2] == 0x21 && out[3] == 0x01 && out[4] == 0x20);
    // SYS_RESET_REQ soft: FE 01 41 00 01 41
    uint8_t one = 1;
    n = mt_encode(MT_SYS_RESET_REQ, &one, 1, out, sizeof(out));
    CHECK(n == 6 && out[5] == 0x41);
    CHECK(mt_encode(0x2101, NULL, 0, out, 4) == 0);
    CHECK(mt_type(0x6101) == MT_TYPE_SRSP && mt_subsys(0x6101) == MT_SUB_SYS);

    mt_parser_t p; mt_parser_reset(&p);
    // real SYS_VERSION SRSP from a CC2652 (Z-Stack 3.x.0, build 20230507): FE 0A 61 02 02 01 02 07 01 6B B1 34 01 + fcs
    uint8_t ver[] = {0xFE, 0x0A, 0x61, 0x02, 0x02, 0x01, 0x02, 0x07, 0x01, 0x6B, 0xB1, 0x34, 0x01, 0x00, 0x00};
    ver[14] = mt_fcs(ver + 1, 13);
    uint8_t stream[64]; size_t sl = 0;
    stream[sl++] = 0x00; stream[sl++] = 0x13; // garbage
    memcpy(stream + sl, ver, sizeof(ver)); sl += sizeof(ver);
    nframes = 0;
    // feed byte by byte (split frames)
    for (size_t i = 0; i < sl; i++) mt_parser_feed(&p, stream + i, 1, on_frame, NULL);
    CHECK(nframes == 1 && last.cmd == 0x6102 && last.len == 10 && last.data[1] == 0x01 && mt_le32(last.data + 5) == 20230507);
    CHECK(p.skipped == 2);
    // bad FCS dropped, next good frame parsed
    uint8_t bad[] = {0xFE, 0x01, 0x41, 0x80, 0x00, 0x00};
    uint8_t good[] = {0xFE, 0x01, 0x45, 0xC0, 0x09, 0x00};
    good[5] = mt_fcs(good + 1, 4);
    nframes = 0;
    mt_parser_feed(&p, bad, sizeof(bad), on_frame, NULL);
    mt_parser_feed(&p, good, sizeof(good), on_frame, NULL);
    CHECK(p.fcs_err == 1 && nframes == 1 && last.cmd == MT_ZDO_STATE_CHANGE_IND && last.data[0] == 9);
    // two frames in one chunk + round trip with payload
    uint8_t pl[200]; for (int i = 0; i < 200; i++) pl[i] = (uint8_t)i;
    uint8_t buf[600]; size_t a = mt_encode(MT_AF_INCOMING_MSG, pl, 200, buf, sizeof(buf));
    size_t b = mt_encode(MT_ZDO_END_DEVICE_ANNCE_IND, pl, 13, buf + a, sizeof(buf) - a);
    nframes = 0; mt_parser_feed(&p, buf, a + b, on_frame, NULL);
    CHECK(nframes == 2 && last.cmd == MT_ZDO_END_DEVICE_ANNCE_IND && last.len == 13 && last.data[12] == 12);
    CHECK(mt_le64((const uint8_t *)"\x01\x02\x03\x04\x05\x06\x07\x08") == 0x0807060504030201ULL);
}

static zcl_attr_t got[8]; static int ngot;
static void on_attr(const zcl_attr_t *a, void *arg) { (void)arg; if (ngot < 8) got[ngot++] = *a; }

static void test_zcl(void)
{
    zcl_hdr_t h;
    // Read attributes response from Basic: fc=0x18, tsn=5, cmd=1; 0x0004 status0 type 0x42 "IKEA of Sweden"; 0x0005 status 0x86; 0x0007 enum8 1
    uint8_t rsp[] = {0x18, 0x05, 0x01,
                     0x04, 0x00, 0x00, 0x42, 0x0E, 'I','K','E','A',' ','o','f',' ','S','w','e','d','e','n',
                     0x05, 0x00, 0x86,
                     0x07, 0x00, 0x00, 0x30, 0x01};
    CHECK(zcl_parse_hdr(rsp, sizeof(rsp), &h) && h.tsn == 5 && h.cmd == 1 && h.hdr_len == 3 && h.manuf == 0);
    ngot = 0;
    int r = zcl_parse_attrs(ZCL_CMD_READ_ATTR_RSP, rsp + 3, sizeof(rsp) - 3, on_attr, NULL);
    CHECK(r == 3 && ngot == 3);
    char s[40];
    CHECK(zcl_attr_str(&got[0], s, sizeof(s)) == 14 && !strcmp(s, "IKEA of Sweden"));
    CHECK(got[1].id == 5 && got[1].status == 0x86);
    int64_t iv; CHECK(zcl_attr_int(&got[2], &iv) && iv == 1);
    // manuf-specific report: temperature int16 -1234 + single float
    uint8_t rep[] = {0x1C, 0x5F, 0x11, 0x07, 0x0A, 0x00, 0x00, 0x29, 0x2E, 0xFB, 0x01, 0x00, 0x39, 0x00, 0x00, 0x20, 0x41};
    CHECK(zcl_parse_hdr(rep, sizeof(rep), &h) && h.manuf == 0x115F && h.tsn == 7 && h.cmd == 0x0A && h.hdr_len == 5);
    ngot = 0;
    CHECK(zcl_parse_attrs(ZCL_CMD_REPORT_ATTR, rep + 5, sizeof(rep) - 5, on_attr, NULL) == 2);
    CHECK(zcl_attr_int(&got[0], &iv) && iv == -1234);
    double d; CHECK(zcl_attr_float(&got[1], &d) && fabs(d - 10.0) < 1e-9);
    // truncated payload -> -1
    CHECK(zcl_parse_attrs(ZCL_CMD_REPORT_ATTR, rep + 5, 4, NULL, NULL) == -1);
    // string with trailing NULs (Xiaomi style) and padding spaces
    uint8_t ms[] = {0x05, 0x00, 0x42, 0x08, 'l','u','m','i',' ',' ', 0, 0};
    ngot = 0; CHECK(zcl_parse_attrs(ZCL_CMD_REPORT_ATTR, ms, sizeof(ms), on_attr, NULL) == 1);
    CHECK(zcl_attr_str(&got[0], s, sizeof(s)) == 4 && !strcmp(s, "lumi"));
    // array of uint8 (len 3) + struct
    uint8_t arr[] = {0x20, 0x03, 0x00, 1, 2, 3};
    CHECK(zclf_value_size(0x48, arr, sizeof(arr)) == 6);
    uint8_t st[] = {0x02, 0x00, 0x20, 0x05, 0x21, 0x34, 0x12};
    CHECK(zclf_value_size(0x4C, st, sizeof(st)) == 7);
    CHECK(zclf_value_size(0x23, NULL, 4) == 4 && zclf_value_size(0x25, NULL, 6) == 6 && zclf_value_size(0xF0, NULL, 8) == 8);
    CHECK(zclf_value_size(0x23, NULL, 3) == -1 && zclf_value_size(0x77, NULL, 8) == -1);
    // half float 0x3C00 = 1.0
    zcl_attr_t hf = {.type = 0x38, .val = (const uint8_t *)"\x00\x3C", .len = 2};
    CHECK(zcl_attr_float(&hf, &d) && d == 1.0);
    // builders
    uint8_t out[64]; uint16_t ids[] = {4, 5, 0x4000};
    size_t n = zclf_build_read(out, sizeof(out), 9, 0, ids, 3);
    CHECK(n == 9 && out[0] == 0 && out[1] == 9 && out[2] == 0 && out[3] == 4 && out[7] == 0x00 && out[8] == 0x40);
    n = zclf_build_read(out, sizeof(out), 9, 0x1037, ids, 1);
    CHECK(n == 7 && out[0] == 0x04 && out[1] == 0x37 && out[2] == 0x10);
    n = zcl_build_config_report(out, sizeof(out), 3, 0, 0x0000, 0x29, 10, 300, 50);
    CHECK(n == 3 + 8 + 2 && out[3] == 0 && out[6] == 0x29 && out[7] == 10 && out[9] == 0x2C && out[10] == 0x01 && out[11] == 50 && out[12] == 0);
    n = zcl_build_config_report(out, sizeof(out), 3, 0, 0x0000, 0x10, 0, 600, 0);
    CHECK(n == 11);
    n = zcl_build_default_rsp(out, sizeof(out), 0x18, 0, 0x22, 0x0A, 0);
    CHECK(n == 5 && out[0] == 0x10 && out[1] == 0x22 && out[2] == 0x0B && out[3] == 0x0A && out[4] == 0);
    uint8_t v = 1; n = zclf_build_write(out, sizeof(out), 1, 0, 0x4003, 0x30, &v, 1);
    CHECK(n == 7 && out[2] == 2 && out[3] == 0x03 && out[4] == 0x40 && out[5] == 0x30 && out[6] == 1);
}

int main(void)
{
    test_mt();
    test_zcl();
    printf("codec: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
