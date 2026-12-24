// Read-only access to the legacy LittleFS volume (Arduino LittleFS, partition label "spiffs", subtype 0x82).
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Mounts the legacy "spiffs" partition READ-ONLY (never formats, never writes), reads /configHw.json into out (NUL-terminated),
// unmounts. Returns the number of bytes read (>0), or a negative value: -1 mount failed, -2 file missing/unreadable,
// -3 file larger than max-1 (out holds the truncated text, still NUL-terminated).
int legacy_lfs_read_hw(char *out, size_t max);

#ifdef __cplusplus
}
#endif
