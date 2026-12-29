#ifndef SETTINGS_H
#define SETTINGS_H

#include "utils/ip6util.h"
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

// All settings groups of the device, one table (settings.c). A group is a config struct kept in NVS as one JSON blob.
// The table makes load<Name>Config() / save<Name>Config() and is what GET /backup exports and POST /restore writes:
// a new group = one row there, nothing in backup.c.

void settings_load_all(void);       // boot: every group from NVS, defaults where nothing is stored
const char *settings_key(int i);    // NVS key of group i = 0.., NULL = end
// Before a restored blob of group i is written: may defuse it. NULL = as it is, else a note for the user
const char *settings_restore_check(int i, cJSON *blob, const ipu_addr_t *reqIp);

// The NVS blobs. Settings go through the table; direct use is only for state that is no setting (hw-cand)
void saveJsonToNvs(const char *key, const cJSON *json);
cJSON *loadJsonFromNvs(const char *key);

// Automations engine (group "automationCfg", main/automation_glue.c). Crash counters are NOT here (NVS "ldr"/"automationCrash", no backup).
typedef struct {
    bool on;          // engine switched on (default off: no task, no queue)
    bool safe;        // safe mode after repeated crash resets; left with POST /api/automation/safe
    float lat, lon;   // for sunrise/sunset, 0/0 = unknown
    uint8_t rate_n;   // per-rule rate limit: runs per window (1..100, default 10)
    uint8_t rate_win; // window, s (1..255, default 10)
    uint16_t rate_off;// rule off after the limit, s (1..3600, default 60)
    uint8_t cap;      // global actions per second (1..100, default 20)
    uint16_t delay;   // engine start delay after boot, s (10..600, default 60)
} AutomationConfigStruct;
extern AutomationConfigStruct automationCfg;
void loadAutomationConfig(AutomationConfigStruct *c);
void saveAutomationConfig(const AutomationConfigStruct *c);

#endif
