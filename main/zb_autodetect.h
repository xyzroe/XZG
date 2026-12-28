#ifndef ZB_AUTODETECT_H
#define ZB_AUTODETECT_H

#include "config.h"
#include "zb_radio.h"
#include <stdbool.h>

// Board autodetect helper, runs BEFORE uarts_start(): listens on a raw UART1 for a live radio on the given pins.
//   Z-Stack ZNP (SYS_PING) at 115200; EZSP (ASH RST -> RSTACK) at the board's baud first, then 115200 / 460800 / 921600 /
//   230400 / 57600. The Gecko bootloader menu ("Gecko Bootloader vX.Y.Z ... BL >") is recognised too, at any probe.
// Line handling (rst / bsl, "act" = the active level, 0 = active low):
//   1. both lines at their idle level, probe;
//   2. nothing answered (and mayReset): one reset pulse (bsl idle), probe again (a hung radio);
//   3. the Gecko bootloader answered: reset with bsl ASSERTED vs idle - if the application answers at the other level the
//      bsl polarity of this board is inverted (bslAct is flipped in the result); if nothing answers there the chip is
//      "bootloader only" (no application image);
//   4. still nothing (EZSP/RAW): enter the bootloader (bsl asserted during reset) and look for the menu at 115200.
// -1 pin = not wired. The lines are released again afterwards.
typedef struct
{
    int tx, rx, rst, bsl;
    int rstAct, bslAct; // active levels from the board entry
    int prefBaud;       // the board's own baud, probed first (0 = none)
    uart_role_t want;   // role declared by the board entry (ZSTACK / EZSP) - only that protocol is probed; RAW = both
    bool mayReset;      // the pins may be pulsed (the board's Ethernet matched): reset / bootloader entry only then
} zb_detect_cfg_t;

typedef struct
{
    uart_role_t role; // RAW = nothing answered
    int baud;         // baud of the answering application (0 unknown)
    int bslAct;       // bsl active level that was found to work (equals the input unless the polarity was flipped)
    bool bootOnly;    // only the Gecko bootloader menu answered: the chip has no application image
    bool bootSeen;    // the Gecko bootloader menu was seen at least once
    char blVer[16];   // Gecko bootloader version, "" unknown
} zb_detect_t;

// Raw UART + control lines as a zb_radio_io_t (UART that no bridge owns, e.g. the paused local coordinator UART).
// Fill port/tx/rx/lines (lines = zb_ctl io, or NULL with c = candidate pins), then open; close releases the driver.
typedef struct
{
    const zb_detect_cfg_t *c;
    const zb_radio_io_t *lines;
    int port, tx, rx;
    bool open;
} zb_raw_uart_t;
bool zb_raw_uart_open(zb_raw_uart_t *d, zb_radio_io_t *io, int baud);
void zb_raw_uart_close(zb_raw_uart_t *d);

// Baud at which the EZSP NCP of this UART answers a reset: first, then the usual ones; 0 = no answer (about 15 s).
int zb_autodetect_ezsp_baud(int port, int tx, int rx, int first);

void zb_autodetect(const zb_detect_cfg_t *c, zb_detect_t *out);
// Puts the radio of the chosen board back into normal application mode (bsl idle, one reset pulse, lines stay idle).
void zb_autodetect_restore(int rst, int rstAct, int bsl, int bslAct);
// Identity of the radio on a raw UART that nobody owns yet (local coordinator UART, before it starts): firmware,
// IEEE and, with control lines (zb_ctl io), the chip model through the ROM loader (TI BSL / Espressif ROM; disruptive).
bool zb_autodetect_identify(int port, int tx, int rx, int baud, uart_role_t role, const zb_radio_io_t *lines,
                            zb_radio_info_t *out);

#endif
