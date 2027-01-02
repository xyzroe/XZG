#ifndef SETTINGS_H
#define SETTINGS_H

#include "utils/ip6util.h"
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"

// All settings groups of the device, one table (settings.c). A group is a config struct kept in NVS as one JSON blob.
// The table makes load<Name>Config() / save<Name>Config() and is what GET /backup exports and POST /restore writes:
// a new group = one row there, nothing in backup.c.

void settings_load_all(void);       // boot: every group from NVS, defaults where nothing is stored
const char *settings_key(int i);    // NVS key of group i = 0.., NULL = end
// Before a restored blob of group i is written: may defuse it. NULL = as it is, else a note for the user
const char *settings_restore_check(int i, cJSON *blob, const ipu_addr_t *reqIp);

// The NVS blobs. Settings go through the table; direct use is only for state that is no setting (hw-cand)
// Writes, commits and reads the blob back (length + CRC). ESP_OK or the error (NO_MEM, nvs_* error, INVALID_SIZE/CRC);
// every failure is logged and noted for the running settings_errs_begin() of this task.
esp_err_t saveJsonToNvs(const char *key, const cJSON *json);
cJSON *loadJsonFromNvs(const char *key);

// Failed settings writes of one request (POST /saveParams, /api/automation/cfg): begin() before the saves, end() after.
// end() returns NULL when all writes worked, else the failed NVS keys, comma separated; the RAM config of every failed
// group is reloaded from NVS, so the running config equals the stored one. Only writes of the calling task count.
void settings_errs_begin(void);
const char *settings_errs_end(void);
void settings_err_note(const char *key); // called by saveJsonToNvs on a failure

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

// LED event table (group "ledCfg", #420): the raw blob of docs/HW_SETTINGS_DESIGN.md section 5 ([0] version, [1] bit 0 RGB,
// [2] rows n, [3] reserved, rows). Kept as JSON like every group: {"v":1,"rgb":0,"rows":"1109..."}; decoded by main/per.c.
typedef struct {
    uint8_t len;      // 0 = nothing stored / unreadable: defaults
    uint8_t buf[36];  // LED_CFG_HDR + LED_CFG_MAX_ROWS
} LedConfigStruct;
extern LedConfigStruct ledCfg;
void loadLedConfig(LedConfigStruct *c);
esp_err_t saveLedConfig(const LedConfigStruct *c);
void loadAutomationConfig(AutomationConfigStruct *c);
esp_err_t saveAutomationConfig(const AutomationConfigStruct *c);

#endif
