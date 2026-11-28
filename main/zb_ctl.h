#ifndef ZB_CTL_H
#define ZB_CTL_H

#include "config.h"

// Radio control lines of uart1 (rst/bsl pins) + optional per-board boot sequences from
// /fs_data/boards.json ("boot": {reset, bsl, run, rejoin}: [[pin, level, ms], ...]).
// Without a sequence the legacy active-low rst/bsl pulses are used.
void zb_ctl_init(const ThisConfigStruct *hw);
void zb_reset(void);          // pulse RST (also leaves flash mode)
void zb_enter_bsl(void);      // RST + BSL low, release RST, then BSL (CC26xx serial bootloader)
void zb_router_rejoin(void);
// Pin-level control for the MT bridge emulation (/sc): report pins and active levels,
// set RST/BSL pins directly (raw physical levels, no sequencing).
void zb_ctl_pin_info(int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active);
void zb_ctl_set_lines(int has_rst, int rst_lvl, int has_bsl, int bsl_lvl);
void zb_ctl_level_info(int *rst_lvl, int *bsl_lvl);  // short BSL pulse (router rejoin trigger on Z-Stack routers)

#endif // ZB_CTL_H
