// Basic 0x0007 PowerSource -> power (homed device.h batteryPowered rules)
#include <stdio.h>
#include <string.h>
#include "zb_power.h"
static int fails;
#define EQ(ps, want) do { const char *g = zb_ps_name(ps); if (strcmp(g, want)) { printf("FAIL ps=0x%02x got %s want %s\n", ps, g, want); fails++; } } while (0)
int main(void)
{
    EQ(0x00, "unknown");
    EQ(0x01, "mains");   // mains single phase
    EQ(0x02, "battery"); // mains 3-phase: homed checks only 0x01/0x04
    EQ(0x03, "battery");
    EQ(0x04, "mains");   // DC
    EQ(0x05, "battery"); // emergency mains constantly powered (homed: not mains)
    EQ(0x06, "battery"); // emergency mains + transfer switch (homed: not mains)
    EQ(0x81, "mains");   // bit7 = battery backup, masked
    EQ(0x83, "battery");
    EQ(0x84, "mains");
    EQ(0x80, "battery"); // bit7 alone: known, (ps&0x7F)=0 -> homed batteryPowered()
    EQ(0x7F, "battery");
    if (zb_ps_battery(0x81) || !zb_ps_battery(0x00)) { printf("FAIL zb_ps_battery\n"); fails++; }
    printf("test_power: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
