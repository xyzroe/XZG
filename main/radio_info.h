#ifndef RADIO_INFO_H
#define RADIO_INFO_H

// Per-UART radio identity cache (RAM only). Filled once at boot by a background task (chip model via
// the ROM loader: TI BSL / Espressif ROM; local coordinator UART: synchronously before the stack starts, then ZNP SYS_VERSION; Silabs: ASH/EZSP version) for UARTs whose role != RAW, refreshed on
// demand (Ping/Version buttons, /api?param=radioInfo&refresh=1). Never touches a UART that has a bridge
// client, is in flash mode or is held by a WS pipe (uarts_probe_begin gate).
#include "cJSON.h"
#include <stdbool.h>
#include <stddef.h>
#include "config.h"
#include "zb_radio.h"

#define RADIO_UARTS 2

typedef enum
{
    RADIO_OP_CACHED = 0, // no UART traffic
    RADIO_OP_PING,       // ZNP SYS_PING / EZSP version (cheap liveness)
    RADIO_OP_VERSION,    // full app-level identity (no BSL)
} radio_op_t;

void radio_info_start(const ThisConfigStruct *hw); // after uarts_start()
void radio_info_set_role(int idx, uart_role_t role); // runtime role change (cache reset + background re-read incl. model)
void radio_info_set_ieee(int idx, const uint8_t ieee_le[8]); // radio tools changed / re-read the address in use
void radio_info_invalidate(int idx, bool reread);    // manual RESET (reread) / BSL (flashing: forget only)
// JSON of UART idx after `op`; NULL on OOM. ok=false + reason ("raw", "off", "busy", "timeout") on failure.
cJSON *radio_info_json(int idx, radio_op_t op);
// Queue a (disruptive, Z-Stack TI BSL / ZBOSS Espressif ROM) loader chip identification + refresh in the background. false = not possible.
void radio_info_reread_held(int idx, const zb_radio_io_t *io, int baud); // local: after a good flash, UART still held
bool radio_info_identify(int idx, const char **reason);
// Cached chip of UART idx for the flasher: EFR32 series when known (board radio field / EZSP tokens), else the
// ROM-loader model ("CC2652P7", "ESP32-H2"); baud = the baud it last answered at (0 unknown). false = no chip known.
bool radio_info_chip(int idx, char *out, size_t size, int *baud);
// The probe lock (one UART owner at a time): the flasher waits for a running probe and blocks new ones. false = timeout.
bool radio_info_lock(int wait_ms);
void radio_info_unlock(void);
// The flasher wrote `type` ("coordinator", "router", ...) version `ver` to UART idx (persisted; shown when no probe answers).
void radio_info_set_flashed(int idx, const char *type, const char *ver);
// The ROM-loader chip model (TI "CC...", "ESP32-...") survives a flash / role change: keep it when nothing replaced it.
void radio_info_keep_chip(int idx, const char *chip);

#include "radio_events.h" // typed event tap for automations (#266)

#endif // RADIO_INFO_H
