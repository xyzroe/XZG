// Legacy XZG (Arduino Preferences) -> XZG_esp-idf JSON config blobs. Pure mapping layer, host-testable.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

// Legacy NVS namespaces (Arduino Preferences)
#define LEGACY_NS_NETWORK "network-config"
#define LEGACY_NS_SYSTEM "system-config"
#define LEGACY_NS_MQTT "mqtt-config"
#define LEGACY_NS_VPN "vpn-config"
#define LEGACY_NS_HW "hw-config"

// Accessors return 0 when the key exists with that type, non-zero otherwise (-> default is used).
// Arduino Preferences: putString=str, putBool=u8, putInt=i32, putULong=u32.
struct legacy_kv_ops {
    void *ctx;
    int (*get_str)(void *ctx, const char *ns, const char *key, char *out, size_t out_len);
    int (*get_u8)(void *ctx, const char *ns, const char *key, uint8_t *out);
    int (*get_i32)(void *ctx, const char *ns, const char *key, int32_t *out);
    int (*get_u32)(void *ctx, const char *ns, const char *key, uint32_t *out);
    int (*ns_exists)(void *ctx, const char *ns);                // 1 if namespace exists
    int (*board_known)(void *ctx, const char *board_name);      // optional (NULL): 1 if name is in boards.json
};

// Output blobs; a member is NULL when the legacy namespace was absent (IDF defaults apply). Free with legacy_import_free().
struct legacy_import_result {
    cJSON *network;  // "network-config"
    cJSON *system;   // "system-config"
    cJSON *mqtt;     // "mqtt-config"
    cJSON *vpn;      // "vpn-config"
    cJSON *hw;       // "hw-config" (only when a legacy board name was found)
    int keys_found;  // number of legacy keys that were read
    int keys_total;  // number of legacy keys that were looked up
};

// Reads the legacy namespaces through ops and builds the IDF blobs. Never writes anything. Returns 0 on success.
int legacy_import_to_json(const struct legacy_kv_ops *ops, struct legacy_import_result *out);
void legacy_import_free(struct legacy_import_result *r);

// Legacy configHw.json text (LittleFS /configHw.json, used when NVS has no hw-config namespace) -> IDF hw-config blob.
// base: optional kv ops for system-config values (serialSpeed/socketPort/tempOffset) and board_known; NULL -> defaults.
// Returns a new cJSON (free with cJSON_Delete) or NULL (bad JSON / empty board name -> IDF autodetect).
cJSON *legacy_hw_from_json(const char *json, const struct legacy_kv_ops *base);

// Printable copy (malloc, caller frees) with secrets (passwords, private/preshared keys) replaced by "***".
char *legacy_import_print_masked(const cJSON *blob);

#ifdef ESP_PLATFORM
// kv ops over the real default NVS partition (read-only).
const struct legacy_kv_ops *legacy_nvs_ops(void);
// Erases the legacy namespaces (network/system/mqtt/vpn/hw-config). NOT called by the bridge yet:
// call only after the IDF blobs were written and verified.
int legacy_erase_legacy_namespaces(void);
#endif

#ifdef __cplusplus
}
#endif
