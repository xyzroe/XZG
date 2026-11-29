#ifndef WG_H
#define WG_H

#include <stdbool.h>
#include <stdint.h>

// WireGuard client (fugo101/wireguard_lwip). Starts in the background after an IP and a valid wall clock exist;
// no-op unless vpnCfg.wgEnable. Config changes take effect after a reboot (same as MQTT).
void wg_start(void);

typedef struct
{
    bool up;           // tunnel interface created
    bool connected;    // peer has a valid session (handshake done)
    uint32_t connected_ms; // uptime (ms) of the last up transition, 0 = not connected
} wg_stats_t;
void wg_stats(wg_stats_t *out);

#endif // WG_H
