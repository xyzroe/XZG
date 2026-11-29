#ifndef RADIO_INFO_H
#define RADIO_INFO_H

// Per-UART radio identity cache (RAM only). Filled once at boot by a background task (TI: chip model via
// the ROM BSL, then ZNP SYS_VERSION; Silabs: ASH/EZSP version) for UARTs whose role != RAW, refreshed on
// demand (Ping/Version buttons, /api?param=radioInfo&refresh=1). Never touches a UART that has a bridge
// client, is in flash mode or is held by a WS pipe (uarts_probe_begin gate).
#include "cJSON.h"
#include "config.h"

#define RADIO_UARTS 2

typedef enum
{
    RADIO_OP_CACHED = 0, // no UART traffic
    RADIO_OP_PING,       // ZNP SYS_PING / EZSP version (cheap liveness)
    RADIO_OP_VERSION,    // full app-level identity (no BSL)
} radio_op_t;

void radio_info_start(const ThisConfigStruct *hw); // after uarts_start()
void radio_info_set_role(int idx, uart_role_t role); // runtime role change (cache reset + background probe)
// JSON of UART idx after `op`; NULL on OOM. ok=false + reason ("raw", "off", "busy", "timeout") on failure.
cJSON *radio_info_json(int idx, radio_op_t op);
// Queue a (disruptive, TI only) BSL chip identification + refresh in the background. false = not possible.
bool radio_info_identify(int idx, const char **reason);

#endif // RADIO_INFO_H
