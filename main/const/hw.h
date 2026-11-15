#ifndef HW_H
#define HW_H

#include "config.h"
#include "utils/common.h"

#define ETH_CFG_CNT 3
#define UART_CFG_CNT 8
#define MIST_CFG_CNT 5
#define BOARD_CFG_CNT 14

// Root configuration structure that includes only configuration indices
typedef struct
{
    char board[50];
    int ethConfigIndex;
    int uart1configIndex;
    int uart2configIndex;
    int mistConfigIndex;
} BrdConfigStruct;

#endif // HW_H