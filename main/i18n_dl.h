// Web UI language on the device (docs/I18N.md): the one translation file /fs_data/json/lang.json, downloaded by the firmware
#pragma once
#include "esp_http_server.h"

void i18n_start(void);   // boot: checks the file in the background, downloads it when missing or built for another version
void i18n_changed(void); // systemCfg.lang or the mirror was changed: download now (the old file of another language is not served)
esp_err_t i18n_serve(httpd_req_t *req); // GET /json/lang.json
