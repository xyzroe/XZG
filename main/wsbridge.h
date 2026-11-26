#ifndef WSBIDGE_H
#define WSBIDGE_H

#include "esp_http_server.h"

// WebSocket /connect: transparent UART1 byte pipe for XZG-MT over plain http.
// While a WS client is attached, extra TCP bridge clients are refused (flash mode).
esp_err_t wsbridge_register(httpd_handle_t server);
int wsbridge_active(void);

#endif // WSBIDGE_H
