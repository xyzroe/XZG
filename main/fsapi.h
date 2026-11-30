#ifndef FSAPI_H
#define FSAPI_H

#include "esp_http_server.h"

// File manager for the LittleFS mount (/fs_data). All paths are absolute and must start with /fs_data.
//   GET  /fs/list?path=/fs_data/dir -> {path,total,used,heap,items:[{n,d,s}]}  (dirs first, streamed)
//   GET  /fs/get?path=..[&dl=1]     -> raw file (dl=1: attachment)
//   POST /fs/put?path=..            -> raw body is written (temp file + rename), overwrites
//   POST /fs/del?path=..            -> delete a file or an empty directory
//   POST /fs/mkdir?path=..          -> create a directory
esp_err_t fsapi_register(httpd_handle_t server);

#endif // FSAPI_H
