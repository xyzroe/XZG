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
// WS pipe sessions count as clients: probes/MQTT/TCP-accept back off while one is open.
void uarts_pipe_client(bool on);

// Exclusive probe access to the radio UART (zb probe): pauses the RX pump briefly.
// Returns false when a client is connected, flash mode is on or the bridge is not running.
// While a probe is active new TCP clients wait in the listen backlog.
bool uarts_probe_begin(int idx);
void uarts_probe_end(int idx);
int uarts_probe_write(int idx, const uint8_t *data, size_t len);
int uarts_probe_read(int idx, uint8_t *buf, size_t len, int timeout_ms);

// RX pump fully paused (bytes accumulate in the driver ring) for long-lived owners.
bool uarts_hold_begin(int idx);
void uarts_hold_end(int idx);

// Exclusive flash mode (upstream #70): while a client owns the radio, additional TCP clients
// are refused and MQTT publish is paused. Auto-leave after 5 min without network traffic.
void uarts_exclusive(bool on);
bool uarts_flash_mode(void);

#endif // UARTS_H
