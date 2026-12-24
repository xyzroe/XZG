#pragma once
#include <stddef.h>
#include <stdint.h>

/* Embedded payload (bootloader and partition table for 4, 8 and 16 MB, boards.json) is stored zlib-compressed (zpack.py, at build time)
   and inflated with the ROM tinfl decompressor. Each call returns a fresh malloc'd buffer (caller frees) or NULL
   (out of memory / corrupt stream: wrong length or adler32). boards.json is NUL-terminated (len excludes the NUL). */
uint8_t *payload_bootloader(int flash_mb, size_t *len);
uint8_t *payload_table(int flash_mb, size_t *len);
char *payload_boards_json(size_t *len);
