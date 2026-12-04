#ifndef ZBPROBE_H
#define ZBPROBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "utils/radio_parse.h"

// TI Z-Stack ZNP (MT) requests on UART idx (0 = uart1, 1 = uart2). The caller must own the UART
// (uarts_probe_begin) - radio_info.c does that. Returns the SRSP payload length or -1 on timeout.
bool znp_ping(int idx, uint16_t *cap, int *rtt);               // SYS_PING
bool znp_version(int idx, znp_version_t *v, int *rtt);         // SYS_VERSION

// TI ROM bootloader identification (zb_bsl_ti.c): enters the BSL with the zb_ctl lines, reads the chip
// id + FCFG registers, ALWAYS resets back to the application. Disruptive (radio reboots, ~2 s).
// model/ieee are filled on success; returns false when the BSL did not answer (model untouched).
bool ti_bsl_identify(int idx, char *model, size_t msize, char *ieee, size_t isize);

// Silabs EmberZNet NCP over ASH (zbprobe_ezsp.c). NOT tested on hardware (no Silabs device on the bench).
typedef struct
{
    uint8_t proto;        // EZSP protocol version
    uint8_t stack_type;
    uint16_t stack_ver;   // BCD nibbles a.b.c.d
    int build;            // VERSION_INFO build, -1 unknown
    char eui64[24];       // "" unknown
    char board[33];       // MFG_BOARD_NAME token, "" unknown
    char mfg[33];         // MFG_STRING token, "" unknown
    bool have_bl;         // getStandaloneBootloaderVersionPlatMicroPhy answered
    uint16_t bl_ver;      // Gecko bootloader version, BCD-ish 0x2402 = 2.04.02 (0xFFFF = none)
    uint8_t plat, micro, phy;
    char chip[24];        // "EFR32MG24" from plat/micro, "" unknown
} ezsp_info_t;
bool ezsp_probe(int idx, ezsp_info_t *out, int *rtt);
// ASH RST only: true when an NCP answers RSTACK within wait_ms (baud scan, cheap).
bool ezsp_ping(int idx, int wait_ms);
// Gecko bootloader menu on the UART (sends CR, parses "Gecko Bootloader vX.Y.Z ... BL >"). The UART must be at 115200.
bool ezsp_bl_menu(int idx, char *ver, size_t vsize);
// "2.04.02" from the bootloader version word; "" when none.
void ezsp_bl_ver_str(uint16_t v, char *out, size_t size);

#endif // ZBPROBE_H
