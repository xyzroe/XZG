#include "hw.h"

// Ethernet configurations
// Don't forget to edit ETH_CFG_CNT !
EthConfig ethConfigs[] = {
    {},
    {.addr = 0, .pwrPin = 12, .mdcPin = 23, .mdiPin = 18, .phyType = ETH_PHY_LAN8720, .clkMode = ETH_CLOCK_GPIO17_OUT}, // .pwrAltPin = 255},  // 1 Olimex-ESP32-POE
    {.addr = 1, .pwrPin = 16, .mdcPin = 23, .mdiPin = 18, .phyType = ETH_PHY_LAN8720, .clkMode = ETH_CLOCK_GPIO0_IN},   // .pwrAltPin = 255},  // 2 WT32-ETH01 / SLZB-06                                                                                                            // 0 No eth cfg
    {.addr = 0, .pwrPin = 5, .mdcPin = 23, .mdiPin = 18, .phyType = ETH_PHY_LAN8720, .clkMode = ETH_CLOCK_GPIO17_OUT},  // .pwrAltPin = 255},  // 3 T-Internet-POE / UZG-01 / HamGeek POE Plus
};

// ZigBee configurations
// Don't forget to edit ZB_CFG_CNT !
/*
UartConfig uartConfigs[] = {
    {},                                                                                                    //{.txPin = 255, .rxPin = 255, .rstPin = 255, .bslPin = 255},                            // 0 No uart cfg
    {.txPin = 4, .rxPin = 36, .rstPin = 16, .bslPin = 32, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},  // 1 UZG-01 / LilyZig / Olizig
    {.txPin = 17, .rxPin = 5, .rstPin = 33, .bslPin = 32, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},  // 2 ZigStar LAN / SLZB-06 / TubesZB-eth
    {.txPin = 33, .rxPin = 32, .rstPin = 12, .bslPin = 14, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR}, // 3 No name China-GW
    {.txPin = 5, .rxPin = 17, .rstPin = 33, .bslPin = 32, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},  // 4 TubesZB-eth_usb
    {.txPin = 16, .rxPin = 5, .rstPin = 33, .bslPin = 32, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},  // 5 TubesZB-poe
    {.txPin = 16, .rxPin = 5, .rstPin = 13, .bslPin = 4, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},   // 6 TubesZB-poe-2022
    {.txPin = 4, .rxPin = 36, .rstPin = 5, .bslPin = 16, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR},   // 7 TubesZB-poe-2023
    {.txPin = 23, .rxPin = 22, .rstPin = 18, .bslPin = 19, .baudRate = 12, .uartRole = CC_ZB_COORDINATOR}, // 8 SLS-classic
};
*/

// Mist configurations
// Don't forget to edit MIST_CFG_CNT !
/*
MistConfig mistConfigs[] = {
    {},                                                                                                                                    //{.btnPin = 255, .btnPlr = 0, .uartSelPin = 255, .uartSelPlr = 0, .ledModePin = 255, .ledModePlr = 0, .ledPwrPin = 255, .ledPwrPlr = 0}, // 0 No mist cfg
    {.btnPin = 35, .btnPlr = 1, .uartSelPin = 33, .uartSelPlr = 1, .ledModePin = 12, .ledModePlr = 1, .ledPwrPin = 14, .ledPwrPlr = 1},    // 1 UZG-01 / CZC255.0
    {.btnPin = 35, .btnPlr = 1, .uartSelPin = 4, .uartSelPlr = 1, .ledModePin = 12, .ledModePlr = 1, .ledPwrPin = 14, .ledPwrPlr = 1},     // 2 SLZB-06
    {.btnPin = 33, .btnPlr = 1, .uartSelPin = 255, .uartSelPlr = 0, .ledModePin = 255, .ledModePlr = 0, .ledPwrPin = 255, .ledPwrPlr = 0}, // 3 SLS-classic
    {.btnPin = 14, .btnPlr = 1, .uartSelPin = 255, .uartSelPlr = 0, .ledModePin = 255, .ledModePlr = 0, .ledPwrPin = 255, .ledPwrPlr = 0}, // 4 T-Internet-POE
};
*/

// Board configurations
// Don't forget to edit BOARD_CFG_CNT !
/*
BrdConfigStruct brdConfigs[] = {
    {},                               // 0
    {"SLS-classic", 0, 8, 0, 3},      // 1
    {"UZG-01", 3, 1, 0, 1},           // 2
    {"SLZB-06", 2, 2, 0, 2},          // 3
    {"ZigStar LAN", 2, 2, 0, 0},      // 4
    {"LilyZig", 3, 1, 0, 4},          // 5
    {"Olizig", 1, 1, 0, 0},           // 6
    {"China-GW", 1, 3, 0, 0},         // 7
    {"TubesZB-eth", 2, 2, 0, 0},      // 8
    {"TubesZB-eth_usb", 2, 4, 0, 0},  // 9
    {"TubesZB-poe", 1, 5, 0, 0},      // 10
    {"TubesZB-poe-2022", 1, 6, 0, 0}, // 11
    {"TubesZB-poe-2023", 1, 7, 0, 0}, // 12
    {"CZC-1.0", 3, 1, 0, 1},          // 13
    {"HG POE Plus", 3, 1, 0, 1},      // 14
};
*/