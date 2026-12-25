#ifndef BOARD_H
#define BOARD_H

#include "config.h"
#include "cJSON.h"

#define BOARDS_FILE "/fs_data/boards.json"

// Board entry JSON (boards.json and NVS hw-config share this shape):
// {"name","vendor","logo","css",
//  "eth":{"phy","addr","pwr","mdc","mdio","clk"},
//  "uart1":{"tx","rx","rst","bsl"}, "uart2":{...},
//  "misc":{"btn","btnPlr","uartSel","uartSelPlr","ledMode","ledModePlr","ledPwr","ledPwrPlr","oneWire",
//          "irTx","irTxPlr","irRx","irRxPlr"}}
// NVS adds "status", "tempOffset" and uart settings.

void board_cfg_defaults(ThisConfigStruct *cfg);
void board_cfg_from_json(ThisConfigStruct *cfg, const cJSON *obj);
// A board picked by the user: profile over defaults. Keeps the temperature offset and the UART port modes (local Zigbee,
// USB) unless the profile has its own "mode" or that port cannot do it (no pins, no radio)
void board_apply(ThisConfigStruct *cfg, const cJSON *board);
void board_cfg_to_json(const ThisConfigStruct *cfg, cJSON *obj);

const char *board_phy_name(eth_type_t phy);
eth_type_t board_phy_from_name(const char *name);
const char *board_clk_name(eth_clock_mode_t clk);
eth_clock_mode_t board_clk_from_name(const char *name);

// Loads boards.json; caller frees with cJSON_Delete. Returns the root object.
cJSON *boards_load(void);
// Returns the "boards" array item with given name or NULL.
const cJSON *boards_find(const cJSON *root, const char *name);

// Probes hardware against boards.json, fills cfg, sets cfg->status and stores
// the candidate names (JSON array) in NVS.
void board_detect(ThisConfigStruct *cfg);
// Candidate board names from the last detection (JSON array), caller frees.
cJSON *board_candidates(void);

bool board_needs_attention(const ThisConfigStruct *cfg);

bool uart_cfg_on(const UartConfig *u);                                  // pins assigned and usable
int board_uart_with_mode(const ThisConfigStruct *cfg, port_mode_t m);   // 1|2 = the UART in that mode, 0 = none
const char *board_uart_modes_check(const ThisConfigStruct *cfg);      // NULL = ok, else the error text
int board_psram_clash(const ThisConfigStruct *cfg); // GPIO of the profile that the PSRAM of this chip needs, -1 = none
const char *board_pins_check(const ThisConfigStruct *cfg);            // UART pins vs Ethernet/misc pins, NULL = ok

#endif
