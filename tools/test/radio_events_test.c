// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/radio_events_test tools/test/radio_events_test.c main/radio_events.c && /tmp/radio_events_test
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "radio_events.h"

static int n, last_uart;
static char last_ev[8], last_json[64];
static int json_null;

static void cb(int uart, const char *event, const char *json)
{
    n++;
    last_uart = uart;
    snprintf(last_ev, sizeof(last_ev), "%s", event);
    json_null = json == NULL;
    snprintf(last_json, sizeof(last_json), "%s", json ? json : "");
}

int main(void)
{
    radio_event_emit(1, "info", NULL); // no subscriber: no-op
    assert(n == 0);
    radio_events_set_cb(cb);
    radio_event_emit(2, "info", NULL);
    assert(n == 1 && last_uart == 2 && !strcmp(last_ev, "info") && json_null);
    radio_event_emit(0, "fw", "{\"state\":\"idle\"}");
    assert(n == 2 && last_uart == 0 && !strcmp(last_ev, "fw") && !json_null && !strcmp(last_json, "{\"state\":\"idle\"}"));
    radio_event_emit(1, NULL, NULL); // malformed: dropped
    assert(n == 2);
    radio_events_set_cb(NULL);
    radio_event_emit(1, "info", NULL);
    assert(n == 2);
    puts("radio_events_test: OK");
    return 0;
}
