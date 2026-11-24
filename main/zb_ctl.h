#ifndef ZB_CTL_H
#define ZB_CTL_H

#include "config.h"

// Reset / bootloader pins of the radio module (both active low, idle high).
void zb_ctl_init(const UartConfig *u);
void zb_reset(void);          // pulse RST
void zb_enter_bsl(void);      // RST + BSL low, release RST, then BSL (CC26xx serial bootloader)
void zb_router_rejoin(void);  // short BSL pulse (router rejoin trigger on Z-Stack routers)

#endif // ZB_CTL_H
