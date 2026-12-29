// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/radio_scan_test tools/test/radio_scan_test.c && /tmp/radio_scan_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "radio_scan_logic.h"

static rs_gate_t gate(rs_mode_t m, rs_proto_t p, bool radio, bool up)
{
    rs_gate_in_t g = {.mode = m, .proto = p, .radio = radio, .net_up = up};
    return rs_gate(&g);
}

int main(void)
{
    // mask / count
    assert(rs_mask_ok(RS_MASK_ALL) && rs_mask_ok(1u << 11) && rs_mask_ok(1u << 26));
    assert(!rs_mask_ok(0) && !rs_mask_ok(1u << 10) && !rs_mask_ok(1u << 27) && !rs_mask_ok(RS_MASK_ALL | 1));
    assert(rs_mask_count(RS_MASK_ALL) == 16 && rs_mask_count((1u << 15) | (1u << 20)) == 2);
    assert(RS_MASK_ALL == 134215680u);

    // body validation + defaults
    rs_params_t o;
    rs_body_t b = {0};
    assert(rs_validate(&b, RS_PROTO_EZSP, &o) == NULL && o.uart == 0 && o.mask == RS_MASK_ALL && o.dur == 3 && o.rep == 1);
    b = (rs_body_t){.has_dur = true, .dur = 7};
    assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "duration"));
    b.dur = 6; assert(rs_validate(&b, RS_PROTO_EZSP, &o) == NULL && o.dur == 6);
    assert(!strcmp(rs_validate(&b, RS_PROTO_ZSTACK, &o), "duration")); // Z-Stack max 5
    b = (rs_body_t){.has_dur = true, .dur = 2.5}; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "duration"));
    b = (rs_body_t){.has_dur = true, .dur = -1}; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "duration"));
    b = (rs_body_t){.has_rep = true, .rep = 0}; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "repeat"));
    b.rep = 11; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "repeat"));
    b.rep = 10; assert(rs_validate(&b, RS_PROTO_EZSP, &o) == NULL && o.rep == 10);
    b = (rs_body_t){.has_uart = true, .uart = 2}; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "uart"));
    b.uart = 1; assert(rs_validate(&b, RS_PROTO_EZSP, &o) == NULL && o.uart == 1);
    b = (rs_body_t){.has_mask = true, .mask = 0}; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "mask"));
    b.mask = 1 << 10; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "mask"));
    b.mask = -5; assert(!strcmp(rs_validate(&b, RS_PROTO_EZSP, &o), "mask"));
    b.mask = 1 << 25; assert(rs_validate(&b, RS_PROTO_EZSP, &o) == NULL && o.mask == 1u << 25);

    // converter 0..255 -> dBm
    assert(rs_rel_to_dbm(0) == -100 && rs_rel_to_dbm(255) == -20 && rs_rel_to_dbm(128) == -60);
    for (int i = 1; i < 256; i++) { assert(rs_rel_to_dbm((uint8_t)i) >= rs_rel_to_dbm((uint8_t)(i - 1))); }

    // EZSP timeout
    assert(rs_ezsp_timeout_ms(0) == 16000 && rs_ezsp_timeout_ms(3) == 128000 && rs_ezsp_timeout_ms(6) == 300000);

    // gates
    rs_gate_t g = gate(RS_MODE_BRIDGE, RS_PROTO_NONE, true, false); assert(!g.supported && !strcmp(g.reason, "raw"));
    g = gate(RS_MODE_OFF, RS_PROTO_EZSP, true, false); assert(!g.supported && !strcmp(g.reason, "off"));
    g = gate(RS_MODE_BRIDGE, RS_PROTO_EZSP, false, false); assert(!g.supported && !strcmp(g.reason, "no_radio"));
    g = gate(RS_MODE_BRIDGE, RS_PROTO_EZSP, true, false); assert(g.supported && !g.needs_confirm && !g.busy);
    g = gate(RS_MODE_BRIDGE, RS_PROTO_ZSTACK, true, false); assert(g.supported && g.needs_confirm); // saved network may be resumed
    g = gate(RS_MODE_LOCAL, RS_PROTO_ZSTACK, true, false); assert(!g.supported && !strcmp(g.reason, "zstack_no_network"));
    g = gate(RS_MODE_LOCAL, RS_PROTO_ZSTACK, true, true); assert(g.supported && g.needs_confirm);
    g = gate(RS_MODE_LOCAL, RS_PROTO_EZSP, true, true); assert(g.supported && g.needs_confirm);
    g = gate(RS_MODE_LOCAL, RS_PROTO_EZSP, true, false); assert(g.supported && !g.needs_confirm);
    g = gate(RS_MODE_LOCAL, RS_PROTO_ZBOSS, true, true); assert(!g.supported && !strcmp(g.reason, "zboss_unknown"));
    rs_gate_in_t in = {.mode = RS_MODE_BRIDGE, .proto = RS_PROTO_EZSP, .radio = true, .clients = true};
    g = rs_gate(&in); assert(g.supported && !strcmp(g.busy, "client"));
    in.flash = true; g = rs_gate(&in); assert(!strcmp(g.busy, "flash"));
    in.scanning = true; g = rs_gate(&in); assert(!strcmp(g.busy, "scan"));
    in = (rs_gate_in_t){.mode = RS_MODE_BRIDGE, .proto = RS_PROTO_EZSP, .radio = true, .pipe = true};
    g = rs_gate(&in); assert(!strcmp(g.busy, "pipe"));
    in = (rs_gate_in_t){.mode = RS_MODE_LOCAL, .proto = RS_PROTO_EZSP, .radio = true, .clients = true}; // local: bridge clients irrelevant
    g = rs_gate(&in); assert(g.supported && !g.busy);

    // result: peak kept across passes, JSON shape
    rs_result_t r;
    rs_reset(&r, 7, 0, RS_PROTO_EZSP, 2, 15, 1798537000LL);
    assert(rs_put(&r, 14, -80, -1) && rs_put(&r, 14, -85, -1) && r.ch[3].dbm == -85 && r.ch[3].peak == -80);
    assert(rs_put(&r, 14, -70, -1) && r.ch[3].peak == -70);
    assert(!rs_put(&r, 10, -50, -1) && !rs_put(&r, 27, -50, -1));
    r.progress = rs_progress(5, 32);
    char js[1400];
    size_t n = rs_status_fmt(js, sizeof(js), &r);
    assert(n > 0 && js[n - 1] == '}');
    assert(strstr(js, "\"id\":7,\"state\":\"running\",\"uart\":0,\"proto\":\"ezsp\",\"unit\":\"dbm\",\"pass\":1,\"repeat\":2,\"progress\":15"));
    assert(strstr(js, "{\"ch\":11,\"dbm\":null,\"peak\":null,\"raw\":null}"));
    assert(strstr(js, "{\"ch\":14,\"dbm\":-70,\"peak\":-70,\"raw\":null}"));
    assert(strstr(js, "{\"ch\":26,"));
    assert(strstr(js, "\"currentChannel\":15,\"error\":null,\"ts\":1798537000}"));
    rs_reset(&r, 8, 1, RS_PROTO_ZSTACK, 1, 0, 1);
    rs_put(&r, 20, rs_rel_to_dbm(128), 128);
    r.state = RS_ERROR; strcpy(r.error, "timeout");
    n = rs_status_fmt(js, sizeof(js), &r);
    assert(strstr(js, "\"unit\":\"relative\"") && strstr(js, "{\"ch\":20,\"dbm\":-60,\"peak\":-60,\"raw\":128}"));
    assert(strstr(js, "\"currentChannel\":null,\"error\":\"timeout\""));
    assert(rs_status_fmt(js, 100, &r) == 0); // too small
    printf("radio_scan_test: OK (%zu bytes)\n", n);
    return 0;
}
