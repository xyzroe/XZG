#pragma once
#include "esp_err.h"
#include "esp_http_server.h"
#include "ldr_logic.h"

bool ldr_supported(void);                 // factory (loader) partition present
void ldr_handoff_init(void);              // boot: read + log + clear the loader result
// Writes the v1 command, points boot at factory and restarts (does not return on success).
// ESP_ERR_NOT_SUPPORTED without a loader partition; *why gets a short reason on refusal.
esp_err_t ldr_handoff_start(const ldr_cmd_t *c, const char **why);
void ldr_get_result(ldr_result_t *out);
const char *ldr_version(void);            // factory loader app version, "none"/"unsupported"
esp_err_t ldr_handoff_register(httpd_handle_t server);   // GET /api/loader/status
