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
    int net_found;   // keys read from network-config
    int sys_found;   // keys read from system-config (by the network and system mappings)
};

// Reads the legacy namespaces through ops and builds the IDF blobs. Never writes anything. Returns 0 on success.
int legacy_import_to_json(const struct legacy_kv_ops *ops, struct legacy_import_result *out);
void legacy_import_free(struct legacy_import_result *r);

// Legacy configHw.json text (LittleFS /configHw.json, used when NVS has no hw-config namespace) -> IDF hw-config blob.
// base: optional kv ops for system-config values (serialSpeed/socketPort/tempOffset) and board_known; NULL -> defaults.
// Returns a new cJSON (free with cJSON_Delete) or NULL (bad JSON / empty board name -> IDF autodetect).
cJSON *legacy_hw_from_json(const char *json, const struct legacy_kv_ops *base);

// Resolves board name/status of an imported hw blob against boards.json (root with "boards"): known name -> status 4;
// unknown (legacy "Multi_N") -> boards with identical pins: 1 -> status 1, several -> status 2 + first applied; none -> unchanged (3).
// Returns the candidate names (caller frees) or NULL.
cJSON *legacy_hw_resolve(cJSON *hw, const cJSON *boards_root);

// Web login of the old firmware -> blob "accessCfg" of the new one (format of main/access.c: user, pass = "<salt>$<hex SHA-256 of salt + password>").
// NULL: the login was off, or name / password are empty or the name is longer than the new firmware takes (32). The password in clear text is
// removed from the network blob in any case, nothing reads it there. salt: 16 hex digits.
cJSON *legacy_access(cJSON *network, const char *salt, void (*sha256)(const uint8_t *d, size_t n, uint8_t out[32]));

// Printable copy (malloc, caller frees) with secrets (passwords, private/preshared keys) replaced by "***".
char *legacy_import_print_masked(const cJSON *blob);


// Erases (via erase callback, 0 = ok) only the legacy namespaces that exist according to ops->ns_exists. Returns the
// number erased, -1 on the first failure. Idempotent. Never touches `storage`.
int legacy_erase_namespaces(const struct legacy_kv_ops *ops, int (*erase)(void *ctx, const char *ns), void *ctx);

#ifdef ESP_PLATFORM
// kv ops over the real default NVS partition (read-only).
const struct legacy_kv_ops *legacy_nvs_ops(void);
// Erases the existing legacy namespaces (network/system/mqtt/vpn/hw-config) in the default NVS partition.
// The bridge calls it right before the finisher, after the IDF blobs were written+verified and the image staged+verified.
int legacy_erase_legacy_namespaces(void);
// 1 = the old settings are there (not erased by legacy_erase_legacy_namespaces(), which starts with this namespace)
int legacy_settings_present(void);
#endif

#ifdef __cplusplus
}
#endif
