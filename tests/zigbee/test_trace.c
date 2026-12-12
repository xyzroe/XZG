// Host test for core/zb_trace.c (levels, NVS persistence, rate limit, hex truncation).
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "zb_port.h"
#include "zb_trace.h"

static uint32_t now;
static int lines;
static char last[256];
static uint8_t kv = 0xFF;
uint32_t zb_ms(void) { return now; }
bool zb_kv_get(const char *k, void *b, size_t l) { if (kv == 0xFF) return false; *(uint8_t *)b = kv; return true; }
bool zb_kv_set(const char *k, const void *b, size_t l) { kv = *(const uint8_t *)b; return true; }
void zb_log(char lvl, const char *tag, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last, sizeof(last), fmt, ap); va_end(ap); lines++;
}

int main(void)
{
    char h[80];
    assert(!strcmp(zb_trace_hex(h, sizeof(h), (const uint8_t *)"\x01\xab", 2, 32), "01ab"));
    uint8_t big[40] = {0};
    zb_trace_hex(h, sizeof(h), big, 40, 32);
    assert(strlen(h) == 64 + 4 && !strcmp(h + 64, "..+8"));
    assert(zb_trace_level() == ZB_TR_EVENTS); // default without NVS
    now = 1000;
    lines = 0;
    zb_trace_frame('<', 0x4481, big, 5); // frames off at level 1
    assert(lines == 0);
    zb_trace_ev("x %d", 1);
    assert(lines == 1 && !strcmp(last, "x 1"));
    assert(zb_trace_set(2, true) && kv == 2);
    assert(!zb_trace_set(3, true));
    lines = 0;
    zb_trace_frame('>', 0x2401, big, 3);
    assert(lines == 1 && !strcmp(last, "MT> 2401 [3] 000000"));
    for (int i = 0; i < 200; i++) zb_trace_frame('<', 0x4481, big, 1); // burst 80
    assert(lines < 90 && zb_trace_dropped() > 100);
    now += 1000; // refill
    zb_trace_frame('<', 0x4481, big, 1);
    assert(strstr(last, "dropped)"));
    zb_trace_set(0, false);
    lines = 0;
    zb_trace_ev("y");
    assert(lines == 0 && kv == 2);
    printf("test_trace: ok\n");
    return 0;
}
