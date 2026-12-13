// Host unit test for main/utils/radio_parse.h:
//   cc -I main -I managed_components/xyzroe__xzg_zigbee_coordinator/include -o /tmp/radio_test tools/test/radio_test.c && /tmp/radio_test
#include <assert.h>
#include "utils/radio_parse.h"

static bool eq(const uint8_t *a, const uint8_t *b, size_t n) { return memcmp(a, b, n) == 0; }

int main(void)
{
    // ZNP SYS_VERSION: transport 2, product 1, 2.7.1, CodeRevision 20260102 (u32 LE)
    uint32_t rev = 20260102;
    uint8_t sv[9] = {2, 1, 2, 7, 1, rev & 0xff, (rev >> 8) & 0xff, (rev >> 16) & 0xff, rev >> 24};
    znp_version_t v;
    assert(znp_parse_version(sv, 9, &v) && v.has_rev && v.rev == 20260102 && v.major == 2 && v.minor == 7 &&
           v.maint == 1 && v.product == 1 && v.transport == 2);
    assert(znp_parse_version(sv, 5, &v) && !v.has_rev && v.rev == 0);
    assert(!znp_parse_version(sv, 4, &v));
    // MT FCS of SYS_VERSION request (len 0, 0x21 0x02) = 0x23
    uint8_t mt[] = {0x00, 0x21, 0x02};
    assert(mt_fcs(mt, 3) == 0x23);

    // BSL checksum: GET_CHIP_ID (0x28) -> frame 03 28 28
    uint8_t gc[] = {0x28};
    assert(bsl_checksum(gc, 1) == 0x28);
    uint8_t mr[] = {0x2a, 0x50, 0x00, 0x13, 0x18, 0x01, 0x01};
    assert(bsl_checksum(mr, sizeof(mr)) == (uint8_t)(0x2a + 0x50 + 0x13 + 0x18 + 2));

    // chip id -> model (ti.ts getChipDescription)
    char m[48];
    const uint8_t id_p7[4] = {0x12, 0x02, 0xf0, 0x00}, dev_p7[4] = {0x2f, 0x70, 0xb7, 0x1b};
    assert(ti_family(id_p7) == TI_FAM_CC26XX && ti_wafer_id(dev_p7) == 0xbb77 && ti_pg_rev(dev_p7) == 1);
    ti_chip_model(id_p7, ti_wafer_id(dev_p7), ti_pg_rev(dev_p7), 0, m, sizeof(m));
    assert(strcmp(m, "CC2652P7") == 0);
    const uint8_t id_1352[4] = {0x12, 0x82, 0xf0, 0x00};
    ti_chip_model(id_1352, 0xbb77, 1, 0, m, sizeof(m));
    assert(strcmp(m, "CC1352P7") == 0);
    const uint8_t id_p2[4] = {0x32, 0x02, 0xf0, 0x00}, dev_p2[4] = {0x2f, 0x10, 0xb4, 0x3b};
    assert(ti_wafer_id(dev_p2) == 0xbb41 && ti_pg_rev(dev_p2) == 3);
    ti_chip_model(id_p2, 0xbb41, 3, 0xc1, m, sizeof(m));
    assert(strcmp(m, "CC2652P2_launchpad") == 0);
    ti_chip_model(id_p2, 0xbb41, 3, 0xfa, m, sizeof(m));
    assert(strcmp(m, "CC2652P2_other") == 0);
    ti_chip_model(id_p2, 0xbb41, 3, 0x00, m, sizeof(m));
    assert(strcmp(m, "CC2652P2") == 0);
    const uint8_t id_rb[4] = {0x31, 0x02, 0xf0, 0x00};
    ti_chip_model(id_rb, 0xbb41, 3, 0, m, sizeof(m));
    assert(strcmp(m, "CC2652RB") == 0);
    const uint8_t id_2538[4] = {0x00, 0x00, 0xb9, 0x64};
    assert(ti_family(id_2538) == TI_FAM_CC2538);
    ti_chip_model(id_2538, 0, 0, 0, m, sizeof(m));
    assert(strcmp(m, "CC2538") == 0);
    ti_chip_model(id_p2, 0xbb41, 2, 0, m, sizeof(m));
    assert(strncmp(m, "Unknown (C:3202,W:BB41,P:2", 26) == 0);
    const uint8_t id_m33[4] = {0x12, 0x0a, 0xf0, 0x00}, dev_m33[4] = {0x2f, 0x80, 0xb7, 0x1b}, rv[4] = {0x01, 0, 0, 0};
    assert(ti_family(id_m33) == TI_FAM_CC26X4 && ti_wafer_id(dev_m33) == 0xbb78);
    ti_m33_model(dev_m33, rv, m, sizeof(m));
    assert(strcmp(m, "CC2674P10 PG2.1") == 0);

    // ASH: pseudo-random sequence (UG101): 42 21 A8 54 2A ...
    uint8_t z[5] = {0};
    const uint8_t rnd[5] = {0x42, 0x21, 0xa8, 0x54, 0x2a};
    ash_randomize(z, 5);
    assert(eq(z, rnd, 5));
    ash_randomize(z, 5);
    assert(z[0] == 0 && z[4] == 0); // involutive
    // CRC-16-CCITT check value "123456789" = 0x29B1
    assert(ash_crc16((const uint8_t *)"123456789", 9) == 0x29b1);
    // RST frame C0 38 BC 7E, ACK(1) 81 60 59 7E (UG101)
    uint8_t out[32], rst = 0xc0, ack = 0x81;
    const uint8_t rst_f[] = {0xc0, 0x38, 0xbc, 0x7e}, ack_f[] = {0x81, 0x60, 0x59, 0x7e};
    assert(ash_build(&rst, 1, out, sizeof(out)) == 4 && eq(out, rst_f, 4));
    assert(ash_build(&ack, 1, out, sizeof(out)) == 4 && eq(out, ack_f, 4));
    // DATA(frm 2, ack 5): EZSP version command 00 00 00 02 -> 25 42 21 A8 56 A6 09 7E (UG101 example)
    uint8_t body[5] = {0x25, 0x00, 0x00, 0x00, 0x02};
    ash_randomize(body + 1, 4);
    const uint8_t data_f[] = {0x25, 0x42, 0x21, 0xa8, 0x56, 0xa6, 0x09, 0x7e};
    assert(ash_build(body, 5, out, sizeof(out)) == 8 && eq(out, data_f, 8));
    // byte stuffing: 0x7E in the body -> 7D 5E; round trip through unstuff + CRC check
    uint8_t sb[3] = {0x00, 0x7e, 0x11};
    int n = ash_build(sb, 3, out, sizeof(out));
    assert(n >= 8 && out[1] == 0x7d && out[2] == 0x5e && out[3] == 0x7d && out[4] == 0x31);
    assert(ash_unstuff_check(out, (size_t)(n - 1)) == 3 && out[1] == 0x7e && out[2] == 0x11);
    out[0] ^= 1;
    assert(ash_unstuff_check(out, 5) == -1); // CRC mismatch

    // EZSP
    ezsp_stack_str(0x7450, m, sizeof(m));
    assert(strcmp(m, "7.4.5.0") == 0);
    const uint8_t vi13[] = {0x00, 0x07, 0x34, 0x12, 7, 4, 5, 0, 0xaa};
    assert(ezsp_version_info_build(vi13, sizeof(vi13), 13) == 0x1234);
    const uint8_t vi14[] = {0, 0, 0, 0, 0x07, 0x01, 0x00, 7, 4, 5, 0, 0xaa};
    assert(ezsp_version_info_build(vi14, sizeof(vi14), 14) == 1);
    const uint8_t vierr[] = {0x01, 0x07, 0, 0, 0, 0, 0, 0, 0};
    assert(ezsp_version_info_build(vierr, sizeof(vierr), 13) == -1);
    uint8_t seq, fc;
    uint16_t fid;
    int off;
    const uint8_t ext[] = {0x01, 0x80, 0x01, 0xaa, 0x00, 0x00};
    assert(ezsp_split(ext, sizeof(ext), &seq, &fc, &fid, &off) && fid == 0xaa && off == 5 && fc == 0x80);
    const uint8_t leg[] = {0x00, 0x80, 0x00, 0x08, 0x02, 0x50, 0x74};
    assert(ezsp_split(leg, sizeof(leg), &seq, &fc, &fid, &off) && fid == 0 && off == 3);

    puts("radio_test: all passed");
    return 0;
}
