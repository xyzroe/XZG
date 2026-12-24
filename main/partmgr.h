#ifndef PARTMGR_H
#define PARTMGR_H

#include "esp_http_server.h"

// Partition tools for the Tools page:
//   GET  /partinfo        -> crash dump summary + app slots (version, state, running / boot flags)
//   GET  /coredump.bin    -> raw core dump image (for `idf.py coredump-info`), 404 when none
//   POST /coredump/erase  -> erase the core dump partition
//   POST /app/boot?label=loader + header X-Confirm: loader -> restart into the loader (else 403)
esp_err_t partmgr_register(httpd_handle_t server);

#endif // PARTMGR_H
