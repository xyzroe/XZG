// Radio event tap (#266): one subscriber pointer, no task, no heap. See radio_events.h.
#include "radio_events.h"
#include <stdatomic.h>

static _Atomic(radio_event_cb_t) s_cb;

void radio_events_set_cb(radio_event_cb_t cb)
{
    atomic_store(&s_cb, cb);
}

void radio_event_emit(int uart, const char *event, const char *json)
{
    radio_event_cb_t cb = atomic_load(&s_cb);
    if (cb && event)
    {
        cb(uart, event, json);
    }
}
