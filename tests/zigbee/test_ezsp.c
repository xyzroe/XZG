// Host unit tests: ASH codec + EZSP frames of adapter/ezsp.c. Build: make -C tests/zigbee test_ezsp
// Golden bytes: UG101 examples, and captures from real NCPs (Sonoff Dongle-M, EmberZNet 9.1.0 / EZSP v19).
#include <stdio.h>
#include <string.h>
#include "ash.h"
#include "utils/radio_parse.h" // ash.c and the driver use these primitives (ash_build, ash_randomize, ezsp_split)

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool eq(const uint8_t *a, const uint8_t *b, size_t n) { return memcmp(a, b, n) == 0; }

static ash_frame_t got[8];
static int ngot;
static void on_frame(const ash_frame_t *f, void *arg) { (void)arg; if (ngot < 8) got[ngot++] = *f; }

static void test_ash(void)
{
    uint8_t out[ASH_WIRE_MAX], body[64];
    // RST frame C0 38 BC 7E, ACK(1) 81 60 59 7E (UG101); NAK(0) A0 54 5D 3A 7E (Dongle-M)
    uint8_t rst = 0xC0, ack = 0x81, nak = 0xA0;
    CHECK(ash_build(&rst, 1, out, sizeof(out)) == 4 && eq(out, (const uint8_t *)"\xC0\x38\xBC\x7E", 4));
    CHECK(ash_build(&ack, 1, out, sizeof(out)) == 4 && eq(out, (const uint8_t *)"\x81\x60\x59\x7E", 4));
    CHECK(ash_build(&nak, 1, out, sizeof(out)) == 5 && eq(out, (const uint8_t *)"\xA0\x54\x7D\x3A\x7E", 5));
    // DATA(frm 2, ack 5): EZSP version command 00 00 00 02 -> 25 42 21 A8 56 A6 09 7E (UG101 example)
    body[0] = 0x25;
    body[1] = 0;
    body[2] = 0;
    body[3] = 0;
    body[4] = 2;
    ash_randomize(body + 1, 4);
    CHECK(ash_build(body, 5, out, sizeof(out)) == 8 && eq(out, (const uint8_t *)"\x25\x42\x21\xA8\x56\xA6\x09\x7E", 8));

    ash_parser_t p;
    ash_parser_reset(&p);
    // Dongle-M: legacy version probe [seq 0][fc 0][id 0][want 0] -> wire 00 42 21 A8 54 AD A8 7E,
    // answer 01 42 A1 A8 47 28 15 23 BF 72 7E = [0][0x80][id 0][v19][stack type 2][9.1]
    const uint8_t q[] = {0x00, 0x42, 0x21, 0xA8, 0x54, 0xAD, 0xA8, 0x7E};
    uint8_t pl[16];
    size_t n = ezsp_frame(0, EZSP_ID_VERSION, (const uint8_t *)"\x00", 1, true, pl);
    CHECK(ash_encode(0x00, pl, n, out, sizeof(out)) == 8 && eq(out, q, 8)); // driver path: randomize + CRC + stuffing
    const uint8_t a[] = {0x01, 0x42, 0xA1, 0xA8, 0x47, 0x28, 0x15, 0x23, 0xBF, 0x72, 0x7E};
    ngot = 0;
    for (size_t i = 0; i < sizeof(a); i++)
        ash_parser_feed(&p, a + i, 1, on_frame, NULL); // byte by byte
    CHECK(ngot == 1 && got[0].ctrl == 0x01 && got[0].len == 7);
    ash_randomize(got[0].data, got[0].len); // bodies arrive randomized
    CHECK(got[0].data[0] == 0 && got[0].data[1] == 0x80 && got[0].data[2] == 0 && got[0].data[3] == 19 && got[0].data[4] == 2);
    uint8_t seq, fc;
    uint16_t fid;
    int off;
    CHECK(ezsp_split(got[0].data, got[0].len, &seq, &fc, &fid, &off) && seq == 0 && fid == 0 && off == 3);
    // RSTACK after RST (ASH v2, code 0x0B), boot noise, NAK, ACK(1) in one chunk
    const uint8_t r[] = {0x00, 0x1A, 0xC1, 0x02, 0x0B, 0x0A, 0x52, 0x7E, 0xA0, 0x54, 0x7D, 0x3A, 0x7E, 0x81, 0x60, 0x59, 0x7E};
    ngot = 0;
    ash_parser_feed(&p, r, sizeof(r), on_frame, NULL);
    CHECK(ngot == 3 && got[0].ctrl == 0xC1 && got[0].len == 2 && got[0].data[0] == 2 && got[0].data[1] == 0x0B);
    CHECK(got[1].ctrl == 0xA0 && got[1].len == 0 && got[2].ctrl == 0x81 && got[2].len == 0 && p.crc_err == 0 && p.skipped == 0);
    // RSTACK at boot: 1A C1 02 02 9B 7B 7E
    const uint8_t b[] = {0x1A, 0xC1, 0x02, 0x02, 0x9B, 0x7B, 0x7E};
    ngot = 0;
    ash_parser_feed(&p, b, sizeof(b), on_frame, NULL);
    CHECK(ngot == 1 && got[0].ctrl == 0xC1 && got[0].data[1] == 0x02);
    // ERROR frame C2 02 51 A8 BD 7E (v14+ body 02 51 = ack timeout) and a CRC error before a good frame
    const uint8_t e[] = {0xC2, 0x02, 0x51, 0xA8, 0xBD, 0x7E, 0x81, 0x60, 0x58, 0x7E, 0x82, 0x50, 0x3A, 0x7E};
    ngot = 0;
    uint32_t ce = p.crc_err;
    ash_parser_feed(&p, e, sizeof(e), on_frame, NULL);
    CHECK(ngot == 2 && got[0].ctrl == 0xC2 && got[0].len == 2 && got[0].data[0] == 0x02 && got[0].data[1] == 0x51 && got[1].ctrl == 0x82);
    CHECK(p.crc_err == ce + 1);
    // Dongle-M extended frame (v19): version(19) 7D 31 43 21 A9 54 2A 06 6A 25 7E
    const uint8_t xq[] = {0x7D, 0x31, 0x43, 0x21, 0xA9, 0x54, 0x2A, 0x06, 0x6A, 0x25, 0x7E};
    n = ezsp_frame(1, EZSP_ID_VERSION, (const uint8_t *)"\x13", 1, false, pl);
    CHECK(ash_encode(0x11, pl, n, out, sizeof(out)) == 11 && eq(out, xq, 11)); // same through the driver path
    // its answer 12 43 A1 A9 54 2A 06 B0 59 05 F3 8A 7E = [1][80][01][00 00][13 02 00 91]
    const uint8_t xa[] = {0x12, 0x43, 0xA1, 0xA9, 0x54, 0x2A, 0x06, 0xB0, 0x59, 0x05, 0xF3, 0x8A, 0x7E};
    ngot = 0;
    ash_parser_feed(&p, xa, sizeof(xa), on_frame, NULL);
    CHECK(ngot == 1 && got[0].ctrl == 0x12 && ash_frm(got[0].ctrl) == 1 && ash_ackn(got[0].ctrl) == 2);
    ash_randomize(got[0].data, got[0].len);
    CHECK(ezsp_split(got[0].data, got[0].len, &seq, &fc, &fid, &off) && seq == 1 && fid == 0 && off == 5 && fc == 0x80);
    CHECK(got[0].data[5] == 19 && got[0].data[6] == 2 && got[0].data[7] == 0 && got[0].data[8] == 0x91);
}

static void test_msg_layouts(void)
{
    ezsp_msg_t m;
    // v19 incomingMessageHandler: ZDO Node_Desc_rsp (0x8002) from ee5e, ieee 7c2c67fffe5890b4, lqi 0xC8
    static const uint8_t v19[] = {0x00, 0x00, 0x00, 0x02, 0x80, 0x00, 0x00, 0x40, 0x01, 0x00, 0x00, 0x07, 0x5e, 0xee,
                                  0xb4, 0x90, 0x58, 0xfe, 0xff, 0x67, 0x2c, 0x7c, 0xff, 0xff, 0xc8, 0xc4, 0, 0, 0, 0,
                                  0x03, 0x07, 0x00, 0x5e};
    CHECK(ezsp_parse_incoming(19, v19, sizeof(v19), &m));
    CHECK(m.profile == 0 && m.cluster == 0x8002 && m.nwk == 0xee5e && m.lqi == 0xC8 && m.len == 3 && m.msg[0] == 7);
    CHECK(!ezsp_parse_incoming(19, v19, sizeof(v19) - 1, &m));
    // v13 incomingMessageHandler: ZCL from ee5e ep1, profile 0104 cluster 0000
    static const uint8_t v13[] = {0x00, 0x04, 0x01, 0x00, 0x00, 0x01, 0x01, 0x40, 0x01, 0x00, 0x00, 0x09, 0xa0, 0xc0,
                                  0x5e, 0xee, 0xff, 0xff, 0x02, 0x18, 0x01};
    CHECK(ezsp_parse_incoming(13, v13, sizeof(v13), &m));
    CHECK(m.profile == 0x0104 && m.cluster == 0 && m.src_ep == 1 && m.nwk == 0xee5e && m.lqi == 0xa0 && m.len == 2);
    // real v13 captures (ZB-GW03 .86, EmberZNet 7.4.5.0), Leleka AQ1 9eb3: temperature read rsp 0x1252 = 46.90 C
    static const uint8_t r13[] = {0x00, 0x04, 0x01, 0x02, 0x04, 0x05, 0x01, 0x40, 0x0d, 0x00, 0x00, 0xc9, 0xff, 0xf4,
                                  0xb3, 0x9e, 0xff, 0xff, 0x09, 0x18, 0x05, 0x01, 0x00, 0x00, 0x00, 0x29, 0x52, 0x12};
    CHECK(ezsp_parse_incoming(13, r13, sizeof(r13), &m));
    CHECK(m.type == 0 && m.cluster == 0x0402 && m.src_ep == 5 && m.dst_ep == 1 && m.nwk == 0x9eb3 && m.lqi == 0xff &&
          m.seq == 0xc9 && m.len == 9 && m.msg[0] == 0x18 && m.msg[2] == 0x01 && m.msg[7] == 0x52 && m.msg[8] == 0x12);
    // real v13 broadcast (type 4) on/off read from Leleka ep2 -> ep4
    static const uint8_t b13[] = {0x04, 0x04, 0x01, 0x06, 0x00, 0x02, 0x04, 0x00, 0x04, 0x00, 0x00, 0xb5,
                                  0xff, 0xf4, 0xb3, 0x9e, 0xff, 0xff, 0x05, 0x00, 0x01, 0x00, 0x00, 0x00};
    CHECK(ezsp_parse_incoming(13, b13, sizeof(b13), &m) && m.type == 4 && m.cluster == 6 && m.src_ep == 2 &&
          m.dst_ep == 4 && m.nwk == 0x9eb3 && m.len == 5 && m.msg[2] == 0x00);
    // real v13 messageSentHandler: broadcast (type 6) to ffff, seq b6, status 0
    static const uint8_t t13[] = {0x06, 0xff, 0xff, 0x04, 0x01, 0x06, 0x00, 0x02, 0x05, 0x00, 0x04, 0x00, 0x00, 0xb6, 0xff, 0x00, 0x00};
    CHECK(ezsp_parse_sent(13, t13, sizeof(t13), &m) && m.status == 0 && m.seq == 0xb6 && m.cluster == 6 && m.src_ep == 2);
    // messageSentHandler v19: status 0x66 (DELIVERY_FAILED), seq 0x07
    static const uint8_t s19[] = {0x66, 0, 0, 0, 0x00, 0x5e, 0xee, 0, 0, 0x02, 0, 0, 0, 0x40, 0x01, 0, 0, 0x07, 0x07, 0, 0};
    CHECK(ezsp_parse_sent(19, s19, sizeof(s19), &m) && m.status == 0x66 && m.seq == 7 && m.tag == 7 && m.cluster == 2);
    static const uint8_t s13[] = {0x00, 0x5e, 0xee, 0x04, 0x01, 0x00, 0x00, 0x01, 0x01, 0x40, 0x01, 0, 0, 0x09, 0x09, 0x00, 0};
    CHECK(ezsp_parse_sent(13, s13, sizeof(s13), &m) && m.status == 0 && m.seq == 9 && m.profile == 0x0104);
}

int main(void)
{
    test_ash();
    test_msg_layouts();
    printf("test_ezsp: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
