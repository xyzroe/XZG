#ifndef UARTS_H
#define UARTS_H

#include "utils/common.h"
#include "config.h"

// Start UART<->TCP bridges from the hardware config. usb_mode: bridge UART1 to the USB (UART0) instead of TCP.
void uarts_start(const ThisConfigStruct *hw); // per port: UartConfig.mode (network / USB bridge; local = left to Zigbee)
int uarts_clients(void); // currently connected TCP clients (all bridges)

typedef struct
{
    int clients;
    uint32_t connect_ms; // uptime (ms) of the first client of the current session, 0 = none
    uint32_t rx_bytes;   // UART -> network
    uint32_t tx_bytes;   // network -> UART
} uart_stats_t;
bool uarts_stats(int idx, uart_stats_t *out); // idx 0 = UART1 bridge, 1 = UART2 bridge; false if not running
// Port traffic for the UI in any mode: bridge counters (network/USB) or, in local mode, the coordinator's own
// transport counters (one source per port, nothing counted twice). false if the port carries nothing.
bool uarts_port_stats(int idx, uart_stats_t *out);

// Runtime baud change of a running bridge (idx 0 = UART1, 1 = UART2). false if the bridge is not running.
bool uarts_set_baud(int idx, int baud);

// Exclusive probe access to the radio UART (zb probe): pauses the RX pump briefly.
// Returns false when a client is connected, flash mode is on or the bridge is not running.
// While a probe is active new TCP clients wait in the listen backlog.
bool uarts_probe_begin(int idx);
void uarts_probe_end(int idx);
int uarts_probe_write(int idx, const uint8_t *data, size_t len);
int uarts_probe_read(int idx, uint8_t *buf, size_t len, int timeout_ms);


// Exclusive flash mode (upstream #70): while a client owns the radio, additional TCP clients
// are refused and MQTT publish is paused. Auto-leave after 5 min without network traffic.
void uarts_exclusive(bool on);
bool uarts_flash_mode(void);

// One Z-Stack SREQ into a running bridge while a host is connected: written between two host frames, its SRSP is
// taken out of the radio->host stream (mt_tap.h). Returns the SRSP status byte, -1 = not sent / no answer.
// Only for short commands whose SRSP is a status (e.g. UTIL_LED_CONTROL 0x27 0x0A).
int uarts_znp_inject(int idx, uint8_t cmd0, uint8_t cmd1, const uint8_t *pl, uint8_t n, int timeout_ms);

#endif // UARTS_H
