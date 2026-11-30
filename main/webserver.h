#ifndef WEBSERVER_H
#define WEBSERVER_H

#include "esp_http_server.h"

// httpd_handle_t start_webserver(void);
#include "utils/common.h"
#include <esp_http_server.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_littlefs.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "api.h"

esp_err_t webserver_start();

#define HTTPD_STACK_SIZE 10240 // measured peak ~2.6 KB; margin for OTA, restore, fw upload
#define MAX_POST_SIZE 4096

#define APP_NAME "XZG"

#endif // WEBSERVER_H