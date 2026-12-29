// Radio channel energy scan (ED scan, ch 11-26): /api/radioscan/caps|start|abort|status + SSE "radioscan".
// Bridge mode: EZSP only, when no client is connected (zb_scan_ezsp_raw, NCP reset before/after). Local coordinator:
// through the component (zb_scan_energy) while the network runs, confirm required. Z-Stack only with a running local
// network, ZBOSS unsupported. No channel change, no active scan. Pure logic: radio_scan_logic.h.
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t radio_scan_register(httpd_handle_t server);
bool radio_scan_busy(int uart_idx); // a scan holds the UART (uart_idx -1 = any)
