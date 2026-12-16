// Manifest + app download for the bridge (esp_http_client, esp_crt_bundle, GitHub redirects followed).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "manifest.h"
#include "flash_plan.h"

/* live progress for the status page */
extern volatile uint32_t g_fetch_done, g_fetch_total;

/* GET the manifest (<= 4 KB) and parse it. allow_http only for the runtime override URL. */
esp_err_t fetch_manifest(const char *url, bool allow_http, struct br_manifest *m, char *err, int errlen);
/* Size probe, no body download and no flash write: opens the app URL (redirects followed), checks status 200 and, when the
   server sends it, Content-Length == manifest app_size. */
esp_err_t fetch_probe_app(const char *url, bool allow_http, const struct br_manifest *m, char *err, int errlen);
/* Stream the app image: header checks (magic, chip, app desc, project_name) on the first bytes, SHA-256 + size vs manifest.
   plan != NULL: written per plan through fw_stage (read-back verified), out_crc = staged CRC32.
   plan == NULL (dry run): nothing is written to flash, only downloaded, checked and hashed. */
esp_err_t fetch_app(const char *url, bool allow_http, const struct br_manifest *m, const struct fp_plan *plan,
                    uint32_t *out_crc, char *err, int errlen);
