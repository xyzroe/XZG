#ifndef UARTS_H
#define UARTS_H

#include "utils/common.h"
#include "config.h"

// Start UART<->TCP bridges from the hardware config. usb_mode: bridge UART1 to the USB (UART0) instead of TCP.
void uarts_start(const ThisConfigStruct *hw, bool usb_mode);
int uarts_clients(void); // currently connected TCP clients (all bridges)

typedef struct
{
    int clients;
    uint32_t connect_ms; // uptime (ms) of the first client of the current session, 0 = none
    uint32_t rx_bytes;   // UART -> network
    uint32_t tx_bytes;   // network -> UART
} uart_stats_t;
bool uarts_stats(int idx, uart_stats_t *out); // idx 0 = UART1 bridge, 1 = UART2 bridge; false if not running

#endif // UARTS_H
