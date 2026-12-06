#ifndef ZB_CTL_H
#define ZB_CTL_H

#include "config.h"
#include "cJSON.h"

#define ZB_CTL_UARTS 2 // idx 0 = uart1, 1 = uart2

typedef enum
{
    ZB_SEQ_RESET = 0,
    ZB_SEQ_BSL,    // enter the bootloader (TI ROM BSL / Silabs Gecko bootloader)
    ZB_SEQ_RUN,    // leave the bootloader: BSL released + reset
    ZB_SEQ_REJOIN, // TI router rejoin pulse on the BSL line
    ZB_SEQ_MAX
} zb_seq_t;

// Radio control lines per UART: pins from the UART's hw config (rstPin/bslPin), sequences from its role
// (zb_ctl.c table; RAW has none). Same code path for UART1 and UART2.
void zb_ctl_init(const ThisConfigStruct *hw);
void zb_ctl_set_role(int idx, uart_role_t role);
void zb_ctl_set_usb(int idx, bool on); // UART is bridged to a USB-UART chip: idle RST/BSL = released (input + pull), never driven
bool zb_ctl_run(int idx, zb_seq_t seq); // false: no such sequence for the role, or a needed pin is missing
bool zb_ctl_has_seq(int idx, zb_seq_t seq);
// Same, in a short-lived task: returns at once (false = no sequence / busy). Line transitions go out as SSE "pins".
bool zb_ctl_run_async(int idx, zb_seq_t seq);
bool zb_ctl_can_bsl(int idx);   // BSL + RUN sequences runnable
bool zb_ctl_can_reset(int idx);
// Lines owned by a sequence / BSL session (manual forcing refused meanwhile).
void zb_ctl_busy(int idx, bool on);
bool zb_ctl_is_busy(int idx);
// Legacy uart1 helpers (MQTT, button).
void zb_reset(void);
void zb_enter_bsl(void);
void zb_router_rejoin(void);

// MT bridge emulation (/sc, /gl, /gpio): pins (-1 = not connected), active levels, logical set (1 = asserted),
// real pad levels.
void zb_ctl_pin_info(int idx, int *rst_pin, int *bsl_pin, int *rst_active, int *bsl_active);
void zb_ctl_set_lines(int idx, int has_rst, int rst_lvl, int has_bsl, int bsl_lvl);
void zb_ctl_level_info(int idx, int *rst_lvl, int *bsl_lvl);

// Manual pin control (UARTs page): name "rst"|"bsl", physical level 0/1, runtime only.
// 0 ok, -1 bad uart/pin (not configured), -2 busy (sequence running or flash mode).
int zb_ctl_manual_set(int idx, const char *name, int level);
cJSON *zb_ctl_pin_json(int idx); // {uart, busy, rst:{pin,level,active,forced}, bsl:{...}}

#endif // ZB_CTL_H
