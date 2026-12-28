// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/radio_flash_test tools/test/radio_flash_test.c && /tmp/radio_flash_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "radio_flash_logic.h"

int main(void)
{
    assert(rfl_kind_from_name("hex") == RFL_KIND_HEX && rfl_kind_from_name("gbl") == RFL_KIND_GBL && rfl_kind_from_name("bin") == RFL_KIND_BIN);
    assert(rfl_kind_from_name("ota") == RFL_KIND_UNKNOWN && rfl_kind_from_name(NULL) == RFL_KIND_UNKNOWN);
    assert(rfl_type_from_name("coordinator") == RFL_TYPE_COORDINATOR && rfl_type_from_name("multipan") == RFL_TYPE_MULTIPAN);
    assert(rfl_type_from_name("x") == RFL_TYPE_UNKNOWN);
    assert(!strcmp(rfl_type_name(RFL_TYPE_ROUTER), "router") && !strcmp(rfl_type_name(9), "unknown"));

    char v[24];
    rfl_ver("20250403", "x", v, sizeof(v)); assert(!strcmp(v, "20250403"));
    rfl_ver("ZBPro_2024<b>", NULL, v, sizeof(v)); assert(!strcmp(v, "ZBPro_2024b"));
    rfl_ver(NULL, "https://h/ti/router/CC1352P2_CC2652P_other_router_20261207.hex", v, sizeof(v)); assert(!strcmp(v, "20261207"));
    rfl_ver("", "router_CC2652P_E72_sdk_5_10_00_48_20210812.hex", v, sizeof(v)); assert(!strcmp(v, "20210812"));
    rfl_ver(NULL, "donglem_mg24_zigbee_stable_1.0.2_115200_9.1.0.gbl", v, sizeof(v)); assert(!strcmp(v, "9.1.0"));
    rfl_ver(NULL, "ot-rcp-2.4.4.0.gbl", v, sizeof(v)); assert(!strcmp(v, "2.4.4.0"));
    rfl_ver(NULL, "nothing_here_115200.hex", v, sizeof(v)); assert(!strcmp(v, ""));
    rfl_ver(NULL, NULL, v, sizeof(v)); assert(!strcmp(v, ""));

    assert(rfl_size_limit(RFL_KIND_HEX) == 2097152 && rfl_size_limit(RFL_KIND_GBL) == 1048576 && rfl_size_limit(RFL_KIND_BIN) == 4194304);

    assert(rfl_url_valid("https://raw.githubusercontent.com/xyzroe/XZG-MT/fw_files/ti/a.hex"));
    assert(!rfl_url_valid("http://example.com/a.hex") && !rfl_url_valid("https://") && !rfl_url_valid("https:///x/yyyy"));
    assert(!rfl_url_valid("https://a.com/a b.hex") && !rfl_url_valid("https://a.com/a\".hex") && !rfl_url_valid(NULL));
    char longu[300] = "https://a.com/";
    memset(longu + 14, 'x', 260);
    longu[274] = 0;
    assert(!rfl_url_valid(longu));
    assert(rfl_baud_valid(115200) && rfl_baud_valid(460800) && !rfl_baud_valid(0) && !rfl_baud_valid(3000000));

    assert(rfl_after_role(RFL_TYPE_COORDINATOR, RFL_KIND_HEX) == RFL_ROLE_ZSTACK);
    assert(rfl_after_role(RFL_TYPE_COORDINATOR, RFL_KIND_GBL) == RFL_ROLE_EZSP);
    assert(rfl_after_role(RFL_TYPE_COORDINATOR, RFL_KIND_BIN) == RFL_ROLE_ZBOSS);
    assert(rfl_after_role(RFL_TYPE_ROUTER, RFL_KIND_HEX) == RFL_ROLE_RAW && rfl_after_role(RFL_TYPE_THREAD, RFL_KIND_BIN) == RFL_ROLE_RAW);
    assert(rfl_after_role(RFL_TYPE_MULTIPAN, RFL_KIND_GBL) == RFL_ROLE_RAW);
    assert(!strcmp(rfl_role_name(RFL_ROLE_EZSP), "ezsp") && !strcmp(rfl_role_name(RFL_ROLE_RAW), "raw"));

    uint32_t c = 0;
    assert(rfl_crc_parse("1a2B3c4d", &c) && c == 0x1a2b3c4d);
    assert(!rfl_crc_parse("1a2b3c4", &c) && !rfl_crc_parse("1a2b3c4g", &c) && !rfl_crc_parse("00000000", &c) && !rfl_crc_parse(NULL, &c));

    assert(rfl_pct(0, 0) == 0 && rfl_pct(50, 200) == 25 && rfl_pct(300, 200) == 100 && rfl_pct(4000000000u, 4000000000u) == 100);

    char b[640];
    rfl_status_t s = {.state = "write", .uart = 1, .src = "url", .pass = "write", .pct = 42, .done = 420, .total = 1000,
                      .msg = "say \"hi\"\n", .chip = "CC2652P7", .has_check = true, .kind = "hex", .family = "CC26X2-704K",
                      .size = 1000, .crc32 = 0x1a2b3c4d, .bl_pin = 15, .bl_level = 0, .bl_enabled = true, .esp_chip = 0,
                      .err = "", .warn = "", .has_after = true, .after_role = "zstack", .after_baud = 115200};
    size_t n = rfl_status_fmt(b, sizeof(b), &s);
    assert(n > 0 && n == strlen(b));
    assert(!strcmp(b, "{\"state\":\"write\",\"uart\":1,\"src\":\"url\",\"pass\":\"write\",\"pct\":42,\"done\":420,\"total\":1000,"
                      "\"msg\":\"say \\\"hi\\\"\\u000a\",\"check\":{\"kind\":\"hex\",\"family\":\"CC26X2-704K\",\"size\":1000,"
                      "\"crc32\":\"1a2b3c4d\",\"blPin\":15,\"blLevel\":0,\"blEnabled\":true,\"signed\":false,\"encrypted\":false,"
                      "\"espChip\":0,\"err\":\"\",\"warn\":\"\"},\"chip\":\"CC2652P7\",\"after\":{\"role\":\"zstack\",\"baud\":115200}}"));
    rfl_status_t idle = {0};
    n = rfl_status_fmt(b, sizeof(b), &idle);
    assert(!strcmp(b, "{\"state\":\"idle\",\"uart\":0,\"src\":\"\",\"pass\":\"\",\"pct\":0,\"done\":0,\"total\":0,\"msg\":\"\",\"chip\":\"\"}"));
    assert(rfl_status_fmt(b, 20, &s) == 0); // does not fit
    puts("radio_flash_test: ok");
    return 0;
}
