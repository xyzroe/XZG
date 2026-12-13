#pragma once
// Host-application hooks of the xzg_zigbee component.
//
// The component has no dependency on the application. Everything it needs from the host is listed here and
// is optional (weak: the component works without it, the feature is just off).
#ifdef __cplusplus
extern "C" {
#endif

// Server-sent events: the component publishes state changes ("zb_state", "zb_device", ...) as JSON text.
// Implement it in the application and forward to the event stream of the web UI, e.g.
//   void zb_sse_send(const char *event, const char *json) { my_events_send(event, json); }
// If it is not defined, no events are sent.
void zb_sse_send(const char *event, const char *json) __attribute__((weak));

#ifdef __cplusplus
}
#endif
