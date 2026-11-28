#ifndef MTBRIDGE_H
#define MTBRIDGE_H

#include "esp_http_server.h"

// XZG-MT bridge emulation (standalone mode): the gateway serves the bridge API itself
// on port 8765, so the MT multi-tool can use it like the native Go bridge.
// Endpoints: /connect (WS->UART pipe), /mdns, /sc (DTR/RTS/baud), /gpio, /gl.
void mtbridge_start(void);
char *mtbridge_mdns_json(void); // cJSON-printed devices array JSON, caller frees
int mtbridge_port_idx(int port); // MT port (6638 / 6639) -> uart idx (0 / 1)

#endif // MTBRIDGE_H
