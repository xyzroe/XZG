#ifndef HEAPDIAG_H
#define HEAPDIAG_H

// Heap/stack measurements, CONFIG_XZG_HEAPDIAG only (docs/HEAP_ANALYSIS.md)
#include "sdkconfig.h"

#if CONFIG_XZG_HEAPDIAG
#include "cJSON.h"
void heapdiag_step(const char *label); // free internal heap at this point of the start
cJSON *heapdiag_json(void);
#else
#define heapdiag_step(label) ((void)0)
#endif

#endif // HEAPDIAG_H
