#pragma once
#include "esp_err.h"
#include "esp_http_server.h"
#include "ldr_logic.h"

bool ldr_supported(void);                 // the partition table has a loader (factory) partition
bool ldr_present(void);                   // ... and an app image is in it
bool ldr_has_roots(void);                 // certs partition valid: without it the loader cannot open https URLs
// First thing after NVS: counts crash resets; LDR_CRASH_MAX without 10 min of uptime in between -> restarts into the loader (LDR_OP_RECOVER)
void ldr_crash_guard(void);
void ldr_handoff_init(void);              // boot: read + log + clear the loader result
void ldr_token_new(char tok[LDR_TOKEN_LEN + 1]);
// Writes the command and makes the loader the boot partition; the caller restarts. On failure nothing is changed.
// ESP_ERR_NOT_SUPPORTED without a loader; *why gets a short reason on refusal.
esp_err_t ldr_handoff_arm(const ldr_cmd_t *c, const char **why);
void ldr_get_result(ldr_result_t *out);
// The running app works: what the loader installed last becomes the last good release
void ldr_confirm_release(void);
// The running build is this release: remember it for recovery (boards that were flashed over USB)
void ldr_learn_release(const char *url, uint32_t size, const uint8_t sha[32]);
// The running build works, release or not: remember what it is for the page of the loader. Reads the whole image (about 1 s)
esp_err_t ldr_good_build(const char *ver);
const char *ldr_version(void);            // factory loader app version, "damaged[ (ver)]"/"none"/"unsupported"
uint8_t ldr_proto(void);                  // protocol of the installed loader, 0 = unknown
void ldr_set_mirror(const char *domain); // GitHub mirror for the loader (ldr key "ghm"), "" = GitHub directly
void ldr_updated(uint8_t proto);          // a new loader image was written
esp_err_t ldr_certs_install(uint8_t *img, size_t len);   // certs partition image of a release; no-op with the same roots
esp_err_t ldr_handoff_register(httpd_handle_t server);   // GET /api/loader/status
