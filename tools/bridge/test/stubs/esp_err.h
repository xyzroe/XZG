// Host stand-ins for the few IDF calls of loader_install.c; the flash behind them is in test_loader_install.c
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG = 0x102, ESP_ERR_INVALID_SIZE = 0x104,
       ESP_ERR_INVALID_RESPONSE = 0x108, ESP_ERR_INVALID_CRC = 0x109 };
