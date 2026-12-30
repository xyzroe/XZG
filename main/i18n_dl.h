// Web UI language on the device (docs/I18N.md): the one language file /json/lang.json (English in the FS image, a download replaces it)
#pragma once
#include "esp_http_server.h"

bool i18n_boot_pending(void); // boot gate (#327): the first language attempt is not over yet
void i18n_start(void);   // boot: checks the file in the background, downloads it when missing or built for another version
void i18n_changed(void); // systemCfg.lang or the mirror was changed: download now (the old file of another language is not served)
esp_err_t i18n_serve(httpd_req_t *req); // GET /json/lang.json; ESP_ERR_NOT_FOUND: serve the FS image file (English)
