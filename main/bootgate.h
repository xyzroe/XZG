#ifndef BOOTGATE_H
#define BOOTGATE_H
// Boot gate (issue #327): on boards without PSRAM the TLS work at boot (release check, loader/certs, language)
// runs before the memory-hungry services (BLE proxy/parser, built-in Zigbee coordinator) take the heap.
// Hard deadline: the services start BOOTGATE_HARD_S after boot whatever happens (utils/bootgate_logic.h).
// The serial bridge and everything else start as before.
#include <stdbool.h>

void bootgate_start(void);   // end of app_main: starts the deferred services now or from a small task
bool bootgate_open(void);    // the deferred services were started (or nothing was deferred)
void bootgate_heap(const char *step); // log line "bootgate: <step> free=.. block=.." (internal heap)

// One TLS session at a time (the heap of a board without PSRAM holds one). Blocks until the slot is free.
void bootgate_tls_begin(const char *what);
void bootgate_tls_end(const char *what);
// Short of heap or a language download (bootgate_ble_pause_wanted(), no PSRAM): begin pauses BLE (proxy/parser) and end resumes it; BLE also
// resumes by itself after BOOTGATE_BLE_PAUSE_MAX_MS. Every begin needs its end on every path.
#endif
