// cc -Wall -Wextra -fsanitize=address,undefined -I main -o /tmp/mqtt_join_test tools/test/mqtt_join_test.c && /tmp/mqtt_join_test
#include <assert.h>
#include <stdio.h>
#include "mqtt_join.h"

static char src[9000];

int main(void)
{
    mqtt_join_t j = {0};
    const char *t = "XZG/ir/send";
    const int tl = (int)strlen(t);
    srand(1);
    for (int i = 0; i < (int)sizeof(src); i++)
        src[i] = (char)('a' + rand() % 26);

    for (int run = 0; run < 2000; run++) // random sizes and pieces
    {
        const int total = run ? 1 + rand() % MQTT_JOIN_MAX : MQTT_JOIN_MAX;
        int off = 1 + rand() % total;
        mqtt_join_res_t r = mqtt_join_begin(&j, t, tl, src, off, total, run & 1);
        while (off < total)
        {
            assert(r == MQTT_JOIN_MORE);
            int n = 1 + rand() % 1024;
            if (n > total - off)
                n = total - off;
            r = mqtt_join_add(&j, src + off, n, off, total);
            off += n;
        }
        assert(r == MQTT_JOIN_DONE && j.total == total && !memcmp(j.buf, src, total) && !j.buf[total]);
        assert(!strcmp(j.topic, t) && j.retained == (run & 1));
        mqtt_join_reset(&j);
    }

    // too long: one answer, the rest is swallowed, then the next message works
    assert(mqtt_join_begin(&j, t, tl, src, 1000, 9000, false) == MQTT_JOIN_TOO_LONG && !j.buf);
    for (int off = 1000; off < 9000; off += 1000)
        assert(mqtt_join_add(&j, src + off, 1000, off, 9000) == MQTT_JOIN_MORE);
    assert(mqtt_join_add(&j, src, 10, 10, 20) == MQTT_JOIN_NONE); // pieces of somebody else's message
    assert(mqtt_join_begin(&j, t, tl, NULL, 0, 0, false) == MQTT_JOIN_DONE && !j.buf[0]);

    // missing piece, new message in between, disconnect
    assert(mqtt_join_begin(&j, t, tl, src, 10, 100, false) == MQTT_JOIN_MORE);
    assert(mqtt_join_add(&j, src, 10, 20, 100) == MQTT_JOIN_NONE && !j.buf && !j.active);
    assert(mqtt_join_begin(&j, t, tl, src, 10, 100, false) == MQTT_JOIN_MORE);
    assert(mqtt_join_begin(&j, t, tl, src, 5, 5, false) == MQTT_JOIN_DONE && !memcmp(j.buf, src, 5));
    mqtt_join_reset(&j);
    assert(mqtt_join_add(&j, src, 10, 10, 100) == MQTT_JOIN_NONE);
    puts("mqtt_join_test: ok");
}
