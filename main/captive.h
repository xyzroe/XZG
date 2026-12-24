#ifndef CAPTIVE_H
#define CAPTIVE_H

#include "esp_err.h"
#include "esp_http_server.h"

// Captive portal for the standalone access point: DNS answers every name with the AP address,
// the OS connectivity probes are redirected to the web UI (the OS then offers to open it).
void captive_dns_start(void);
void captive_dns_stop(void);
esp_err_t captive_register(httpd_handle_t server);

#endif
