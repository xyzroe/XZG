#ifndef MTPROXY_H
#define MTPROXY_H

#include "esp_http_server.h"

// Streaming reverse proxy for the XZG-MT web UI: GET /mt/* -> https://mt.xyzroe.cc/*.
// Keeps zero files on the device and lets the browser stay on plain http.
esp_err_t mtproxy_register(httpd_handle_t server);

#endif // MTPROXY_H
