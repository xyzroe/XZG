#include <ctype.h>
#include "zb_lib.h"

// TODO(line B): fetch, cache, negative cache, index
uint32_t zb_lib_hash(const char *manuf, const char *model)
{
    uint32_t h = 2166136261u;
    for (const char *p = manuf; p && *p; p++) h = (h ^ (uint8_t)tolower((unsigned char)*p)) * 16777619u;
    h = (h ^ 0x1f) * 16777619u;
    for (const char *p = model; p && *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    return h;
}
