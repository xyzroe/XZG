#pragma once
// Byte transport for radio drivers: tcp://host:port (remote XZG/serial bridge) or local UART.
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "zb_adapter.h"
typedef struct {
    const char *name;
    esp_err_t (*open)(const zb_transport_cfg_t *c);
    int (*read)(uint8_t *buf, size_t len, uint32_t timeout_ms); // >0 bytes, 0 timeout, <0 error (link lost)
    int (*write)(const uint8_t *buf, size_t len);              // bytes or <0
    void (*close)(void);
    void (*stats)(zb_transport_stats_t *out);                  // byte/connect/error counters of THIS transport (own traffic, not the UART bridge)
} zb_transport_t;
extern const zb_transport_t zb_transport_tcp;
extern const zb_transport_t zb_transport_uart;
const zb_transport_t *zb_transport_for(const zb_transport_cfg_t *c);
