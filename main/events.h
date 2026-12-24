#ifndef EVENTS_H
#define EVENTS_H

#include "esp_http_server.h"

// Server-sent events (/events). The web UI listens to `root_update` (changed root values, then "finish")
// and other named events; replaces polling /api?action=1&param=root.
esp_err_t events_register(httpd_handle_t server);
void events_send(const char *event, const char *data); // broadcast one event (data without newlines)
int events_clients(void);

#endif // EVENTS_H
