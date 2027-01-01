#ifndef LDR_WRITE_LOGIC_H
#define LDR_WRITE_LOGIC_H
// Loader image writer (issue #373): the first flash sector (image header) is kept in RAM and written last, after the
// rest of the image. An interrupted download then leaves a blank header: the loader reads as "none"/damaged, never
// as a valid-looking image with the new version. Host-tested in tools/test/ldr_write_test.c.
#include <stddef.h>

#define LDRW_HOLD 4096u // one flash sector; the first erase step always covers it

// Bytes at the start of a chunk at image offset off (length len) that belong to the held header.
static inline size_t ldrw_held(size_t off, size_t len, size_t hold)
{
    if (off >= hold)
        return 0;
    return len < hold - off ? len : hold - off;
}

// The image is complete after a chunk: the held header is written now.
static inline int ldrw_complete(size_t written, size_t size) { return size > 0 && written >= size; }
#endif
