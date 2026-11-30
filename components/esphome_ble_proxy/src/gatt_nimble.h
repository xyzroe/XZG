/* NimBLE GATT-client backend for the ESPHome BLE proxy API server (implements gatt_backend_t). */
#ifndef GATT_NIMBLE_H
#define GATT_NIMBLE_H
#include "gatt_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Backend vtable (static). max_conn is clamped to 1..3 and GATT_MAX_CONN. */
const gatt_backend_t *gatt_nimble_get(unsigned max_conn);
/* Links in use (connecting or established). Safe from any task (read-only snapshot). */
unsigned gatt_nimble_used(void);
unsigned gatt_nimble_limit(void);
/* Scan helpers implemented in ble_scan.c (host task only). */
void esphome_ble_scan_pause(void);
void esphome_ble_scan_resume(void);

#ifdef __cplusplus
}
#endif
#endif
