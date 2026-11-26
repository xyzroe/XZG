#ifndef ZBPROBE_H
#define ZBPROBE_H

#include "cJSON.h"

// mode 0 = ZNP SYS_PING (capabilities), 1 = ZNP SYS_VERSION.
// Returns cJSON {ok, rtt, cap|version, type} or NULL if busy/OOM. Caller deletes.
// Fails (NULL or ok=false) when a bridge client is connected or the radio is silent.
cJSON *zb_probe(int mode);

#endif // ZBPROBE_H
