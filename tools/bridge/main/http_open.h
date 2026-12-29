// Shared by both profiles (LOADER + LEGACY_BRIDGE).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_http_client.h"

/* opens url, follows up to 5 redirects, returns a client positioned at the body (status 200) or NULL (err filled).
   allow_http: plain http allowed (caller must then verify a SHA-256). Close with esp_http_client_close+cleanup. */
extern char g_ghm[];   /* GitHub mirror domain, http_open.c */
esp_http_client_handle_t http_open(const char *url, bool allow_http, int64_t *len, char *err, int errlen);
/* PEM roots (NUL-terminated) used instead of the built-in bundle; LOADER sets it from the certs partition (no fallback) */
extern const char *g_http_roots;
