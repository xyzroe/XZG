#ifndef ZB_AUTODETECT_H
#define ZB_AUTODETECT_H

#include "config.h"

// Board autodetect helper, runs BEFORE uarts_start(): listens on a raw UART1 for a live radio on the given
// pins. Z-Stack ZNP (SYS_PING) at 115200, then EZSP (ASH RST -> RSTACK) at 115200 / 460800. No line is toggled.
// Returns UART_ROLE_ZSTACK / UART_ROLE_EZSP or UART_ROLE_RAW when nothing answered.
// rst / bsl (active low) are held at their idle level (high) during the probe so a radio that sits in reset or in
// the bootloader because of floating lines can answer; they are released again afterwards. -1 = not wired.
// want = the role the board entry declares (ZSTACK / EZSP): only that protocol is probed; RAW = try both.
uart_role_t zb_autodetect_role(int tx, int rx, int rst, int bsl, uart_role_t want);
// Puts the radio of the chosen board back into normal application mode (BSL idle, one reset pulse, lines stay idle).
void zb_autodetect_restore(int rst, int bsl);

#endif
