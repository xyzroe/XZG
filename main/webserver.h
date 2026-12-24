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

#define HTTPD_STACK_SIZE 8192 // measured peak 4.3 KB (all pages, API, backup, restore, upload)
#define MAX_POST_SIZE 4096

#endif // WEBSERVER_H