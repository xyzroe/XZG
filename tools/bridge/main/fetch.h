// Manifest + file download for the bridge (esp_http_client, own CA bundle, GitHub redirects followed).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "manifest.h"

extern volatile uint32_t g_fetch_done, g_fetch_total;   /* progress for the status page */

/* allow_http: only for a test server (XZG_RELEASE_BASE or the runtime override) */
esp_err_t fetch_manifest(const char *url, bool allow_http, const xzg_layout_t *lay, struct br_release *r, char *err, int errlen);
/* Opens the URL and compares Content-Length with the manifest; no body, no flash write */
esp_err_t fetch_probe(const char *url, bool allow_http, const struct br_file *f, char *err, int errlen);
/* Size, SHA-256 and, with project != NULL, the app header are checked. addr = 0: nothing is written (dry run) */
esp_err_t fetch_file(const char *url, bool allow_http, const struct br_file *f, const char *project, uint32_t addr, char *err, int errlen);
