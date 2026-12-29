// certs partition access on the device (both profiles). No embedded fallback roots.
#pragma once
#include <stddef.h>
#include "esp_err.h"

/* loads the active copy; *pem stays valid (static) until the next certs_load/certs_write. NULL = no valid copy */
const char *certs_load(void);
/* writes pem (NUL-terminated, <= CERTS_MAX_DATA incl. NUL) into the inactive copy with seq+1, reads back and verifies;
   the new copy becomes active only after verification (old one untouched). */
esp_err_t certs_write(const char *pem, size_t len_with_nul);
/* seq of the active copy, 0 = none (after certs_load/certs_write) */
unsigned certs_seq(void);
/* frees the RAM copy (the app keeps only its parsed roots, main/tls_roots.c); certs_load reads again */
void certs_unload(void);
