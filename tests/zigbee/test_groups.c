// Host unit tests: Zigbee groups (homed ZigBee::groupRequest / groupAction + group state, MQTT, discovery).
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "zb_zclf.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static void test_frames(void)
{
    uint8_t b[16];
    // homed: zclHeader(FC_CLUSTER_SPECIFIC, tsn, 0x00) + groupId LE + empty name
    size_t n = zcl_build_group(b, sizeof(b), 0x2A, ZCL_GROUP_ADD, 0x1234);
    CHECK(n == 6 && !memcmp(b, (const uint8_t[]){0x01, 0x2A, 0x00, 0x34, 0x12, 0x00}, 6));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_REMOVE, 1);
    CHECK(n == 5 && !memcmp(b, (const uint8_t[]){0x01, 0x03, 0x03, 0x01, 0x00}, 5));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_REMOVE_ALL, 0);
    CHECK(n == 3 && !memcmp(b, (const uint8_t[]){0x01, 0x03, 0x04}, 3));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_VIEW, 7);
    CHECK(n == 5 && !memcmp(b, (const uint8_t[]){0x01, 0x03, 0x01, 0x07, 0x00}, 5));
    n = zcl_build_group(b, sizeof(b), 3, ZCL_GROUP_GET_MEMBERSHIP, 7);
    CHECK(n == 6 && !memcmp(b, (const uint8_t[]){0x01, 0x03, 0x02, 0x01, 0x07, 0x00}, 6));
    CHECK(zcl_build_group(b, 2, 3, ZCL_GROUP_ADD, 7) == 0);
}

static void test_responses(void)
{
    zcl_hdr_t h;
    zcl_group_rsp_t r;
    const uint8_t add_ok[] = {0x09, 0x2A, 0x00, 0x00, 0x34, 0x12};
    CHECK(zcl_parse_group_rsp(add_ok, sizeof(add_ok), &h, &r) && r.cmd == ZCL_GROUP_ADD && !r.status && r.group == 0x1234);
    const uint8_t dup[] = {0x09, 0x2A, 0x00, 0x8A, 0x34, 0x12};     // STATUS_DUPLICATE_EXISTS
    CHECK(zcl_parse_group_rsp(dup, sizeof(dup), &h, &r) && r.status == ZCL_GROUP_STATUS_DUPLICATE);
    const uint8_t nospace[] = {0x09, 1, 0x00, 0x89, 1, 0};
    CHECK(zcl_parse_group_rsp(nospace, sizeof(nospace), &h, &r) && r.status == ZCL_GROUP_STATUS_NO_SPACE && r.group == 1);
    const uint8_t view[] = {0x09, 1, 0x01, 0x00, 0x05, 0x00, 3, 'A', 'B', 'C'};
    CHECK(zcl_parse_group_rsp(view, sizeof(view), &h, &r) && r.cmd == ZCL_GROUP_VIEW && r.group == 5 && r.name_len == 3 && !memcmp(r.name, "ABC", 3));
    const uint8_t memb[] = {0x09, 1, 0x02, 0xFE, 2, 0x05, 0x00, 0x34, 0x12};
    CHECK(zcl_parse_group_rsp(memb, sizeof(memb), &h, &r) && r.capacity == 0xFE && r.n_list == 2 && r.list[3] == 0x12);
    const uint8_t rm[] = {0x09, 1, 0x03, 0x8B, 0x05, 0x00};
    CHECK(zcl_parse_group_rsp(rm, sizeof(rm), &h, &r) && r.cmd == ZCL_GROUP_REMOVE && r.status == ZCL_GROUP_STATUS_NOT_FOUND);
    const uint8_t shortv[] = {0x09, 1, 0x01, 0x00, 0x05, 0x00, 9, 'A'};
    CHECK(!zcl_parse_group_rsp(shortv, sizeof(shortv), &h, &r));
    const uint8_t notc[] = {0x08, 1, 0x0A, 0, 1, 0x10, 1};
    CHECK(!zcl_parse_group_rsp(notc, sizeof(notc), &h, &r));
}

int main(void)
{
    test_frames();
    test_responses();
    printf("test_groups: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
