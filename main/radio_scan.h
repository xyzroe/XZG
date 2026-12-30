// Radio channel energy scan (ED scan, ch 11-26): /api/radioscan/caps|start|abort|status + SSE "radioscan".
// Bridge mode: EZSP only, when no client is connected (zb_scan_ezsp_raw, NCP reset before/after). Local coordinator:
// through the component (zb_scan_energy) while the network runs, confirm required. Z-Stack only with a running local
// network, ZBOSS unsupported. No channel change, no active scan. Pure logic: radio_scan_logic.h.
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t radio_scan_register(httpd_handle_t server);
bool radio_scan_busy(int uart_idx);
bool radio_scan_running(void); // a scan job exists (any UART) // a scan holds the UART (uart_idx -1 = any)

// Radio chip LED (TI Z-Stack UTIL_LED_CONTROL, led 1) in any mode: local coordinator (radio loan), bridge without a
// client (probe gate) or with a client (one frame between the host's frames, its answer taken out of the stream).
// 0 = done (status 0), -1 = failed / busy, -2 = not supported (not Z-Stack, port off).
int radio_led(int uart_idx, bool on);
