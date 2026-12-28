#ifndef RADIO_EVENTS_H
#define RADIO_EVENTS_H

// Typed copy of SSE "radio" / "radio_fw" for automations (#266). uart: 1-based UART number (0 = none, e.g. an
// idle flasher); event: "info" (radio identity / state of this UART changed, read radio_info_json(uart - 1,
// RADIO_OP_CACHED)) or "fw" (radio firmware-update state changed; json = the same status JSON as SSE "radio_fw",
// phase changes only, no progress ticks). json is NULL for "info". All pointers are borrowed for the length of the
// call. Runs in the emitting task (radio info job / flash job / caller of radio_info_invalidate): must not block and
// must not call back into radio_info / radio_flash. NULL = off (default; SSE output is the same either way).
typedef void (*radio_event_cb_t)(int uart, const char *event, const char *json);
void radio_events_set_cb(radio_event_cb_t cb);
// Internal: deliver one event to the subscriber (no-op without one). Called next to events_send().
void radio_event_emit(int uart, const char *event, const char *json);

#endif // RADIO_EVENTS_H
