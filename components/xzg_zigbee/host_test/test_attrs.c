// Host test: Read Attributes Response parsing into per-attribute status (ok / unsupported / error / timeout).
#include <stdio.h>
#include <string.h>
#include "zb_attrs.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
static const char *st(cJSON *a, int ep, int c, int at) { return cJSON_GetObjectItem(zb_attrs_entry(a, ep, c, at), "st")->valuestring; }
int main(void)
{
    cJSON *a = cJSON_CreateArray();
    uint16_t k[16];
    CHECK(zb_attrs_known(0x0B04, k, 16) == 9 && k[0] == 0x0505);
    CHECK(zb_attrs_known(0x1234, k, 16) == 0);
    zb_attrs_pending(a, 1, 0x0B04, 0x0505, 1000);
    zb_attrs_pending(a, 1, 0x0B04, 0x0600, 1000);
    zb_attrs_pending(a, 1, 0x0B04, 0x0601, 1000);
    zb_attrs_pending(a, 1, 0x0B04, 0x0602, 1000);
    // 0505 ok uint16 230, 0600 unsupported, 0601 status 0x87 (invalid value -> error)
    const uint8_t rsp[] = {0x05, 0x05, 0x00, 0x21, 0xE6, 0x00, 0x00, 0x06, 0x86, 0x01, 0x06, 0x87};
    CHECK(zb_attrs_apply(a, 1, 0x0B04, 0x01, rsp, sizeof(rsp), 5) == 3);
    CHECK(!strcmp(st(a, 1, 0x0B04, 0x0505), "ok"));
    CHECK(cJSON_GetObjectItem(zb_attrs_entry(a, 1, 0x0B04, 0x0505), "value")->valueint == 230);
    CHECK(!strcmp(st(a, 1, 0x0B04, 0x0600), "unsupported"));
    CHECK(cJSON_GetObjectItem(zb_attrs_entry(a, 1, 0x0B04, 0x0600), "status")->valueint == 0x86);
    CHECK(!strcmp(st(a, 1, 0x0B04, 0x0601), "error"));
    CHECK(zb_attrs_expire(a, 3000, 5000) == 0);
    CHECK(zb_attrs_expire(a, 7000, 5000) == 1 && !strcmp(st(a, 1, 0x0B04, 0x0602), "timeout"));
    CHECK(!strcmp(st(a, 1, 0x0B04, 0x0603), "notRead"));
    // string value from Basic
    const uint8_t b[] = {0x05, 0x00, 0x00, 0x42, 0x03, 'S', '6', '0'};
    CHECK(zb_attrs_apply(a, 1, 0x0000, 0x01, b, sizeof(b), 6) == 1);
    CHECK(!strcmp(cJSON_GetObjectItem(zb_attrs_entry(a, 1, 0, 5), "value")->valuestring, "S60"));
    // truncated frame -> error, no crash
    const uint8_t bad[] = {0x05, 0x05, 0x00, 0x21, 0xE6};
    CHECK(zb_attrs_apply(a, 1, 0x0B04, 0x01, bad, sizeof(bad), 7) < 0);
    // report (0x0A) updates value too
    const uint8_t rep[] = {0x05, 0x05, 0x21, 0xE7, 0x00};
    CHECK(zb_attrs_apply(a, 1, 0x0B04, 0x0A, rep, sizeof(rep), 8) == 1);
    CHECK(cJSON_GetObjectItem(zb_attrs_entry(a, 1, 0x0B04, 0x0505), "value")->valueint == 231);
    cJSON_Delete(a);
    printf("test_attrs: %s\n", fails ? "FAILED" : "OK");
    return fails != 0;
}
