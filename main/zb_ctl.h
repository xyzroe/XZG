#ifndef ZB_CTL_H
#define ZB_CTL_H

#include "config.h"

#define ZB_CTL_UARTS 2 // idx 0 = uart1, 1 = uart2

// Radio control lines (rst/bsl pins) of uart1 and uart2 + optional per-board boot sequences from
// /fs_data/boards.json ("boot": {reset, bsl, run, rejoin}: [[pin, level, ms], ...]).
// Without a sequence the legacy active-low rst/bsl pulses are used. zb_reset/zb_enter_bsl/zb_router_rejoin act on uart1.
void zb_ctl_init(const ThisConfigStruct *hw);
void zb_reset(void);          // pulse RST (also leaves flash mode)
void zb_enter_bsl(void);      // RST + BSL low, release RST, then BSL (CC26xx serial bootloader)
void zb_router_rejoin(void);
// Per UART idx (0 = uart1 with the board sequences, 1 = uart2 with legacy pulses).
void zb_reset_idx(int idx);
void zb_enter_bsl_idx(int idx);
void zb_router_rejoin_idx(int idx);
void zb_run_idx(int idx);        // leave BSL: board "run" sequence or BSL released + reset
bool zb_ctl_can_bsl(int idx);    // rst+bsl lines (or a board bsl sequence) exist
bool zb_ctl_can_reset(int idx);
// Pin-level control for the MT bridge emulation (/sc, /gl, /gpio) per UART idx: pins (-1 = not connected),
// active levels (from the board sequences, default low), logical line set (1 = asserted), shadow of driven levels.
void zb_ctl_pin_info(int idx, int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active);
void zb_ctl_set_lines(int idx, int has_rst, int rst_lvl, int has_bsl, int bsl_lvl);
void zb_ctl_level_info(int idx, int *rst_lvl, int *bsl_lvl);

#endif // ZB_CTL_H
