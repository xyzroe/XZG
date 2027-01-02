#ifndef ACCESS_H
#define ACCESS_H

// Web login + IP allow/deny lists per service. Config in NVS key "accessCfg" (accessCfg), edited on the General page.
//  - login: HTTP Basic (curl/scripts) or the /login form (session cookie), password stored as salted SHA-256
//  - lists: IPv4 / IPv6 / CIDR entries ("192.168.1.0/24", "2001:db8::/32", "fe80::/10"); deny always wins; a non-empty allow list blocks every other address; both apply
//    only to the services ticked in `svc`.
#include <stdbool.h>
#include <stdint.h>
#include "esp_http_server.h"
#include "cJSON.h"
#include "esp_err.h"
#include "utils/ip6util.h"

#define ACC_SVC_WEB 1u    // web UI, API, OTA, file manager, logs
#define ACC_SVC_BRIDGE 2u // TCP serial bridge ports (Zigbee coordinator access)
// 4u was ACC_SVC_WS (XZG-MT endpoints, removed): a stored svc with this bit loads, the bit is dropped
#define ACC_SVC_BLE 8u    // ESPHome / Bluetooth proxy API
#define ACC_SVC_ALL (ACC_SVC_WEB | ACC_SVC_BRIDGE | ACC_SVC_BLE)

#define ACC_LIST_LEN 512 // IPv6 entries are long

typedef struct
{
    bool authEn;
    char user[33];
    char pass[100]; // "<salt hex>$<sha256 hex>", empty = no password set
    bool listEn;
    char allow[ACC_LIST_LEN];
    char deny[ACC_LIST_LEN];
    uint8_t svc; // ACC_SVC_* mask the lists apply to
} AccessConfigStruct;

extern AccessConfigStruct accessCfg;

void loadAccessConfig(AccessConfigStruct *c);
esp_err_t saveAccessConfig(const AccessConfigStruct *c);
void serializeAccessConfigToJson(const AccessConfigStruct *c, cJSON *obj); // never includes the password
void access_from_json(AccessConfigStruct *c, const cJSON *obj);            // NVS blob "accessCfg", with the password hash
void access_to_json(const AccessConfigStruct *c, cJSON *obj);
const char *access_restore_check(cJSON *obj, const ipu_addr_t *reqIp);             // see settings_restore_check()
void access_apply(void);                                                   // after accessCfg changed: re-parse lists, drop sessions

// Applies General-page form fields (strings). `reqIp` = address of the browser that saves; returns NULL on success or an
// error text (nothing changed) - e.g. when the new rules would lock this browser out.
const char *access_update_from_form(const cJSON *form, const ipu_addr_t *reqIp); // reqIp NULL = unknown

bool access_ip_allowed(const ipu_addr_t *ip, unsigned svc); // IPv4 as ::ffff:a.b.c.d
bool access_fd_allowed(int fd, unsigned svc); // accepted TCP socket; closes nothing
bool access_same_origin(httpd_req_t *req); // Origin absent or equal to Host (CSRF guard; scripts send no Origin)
bool access_req_ip(httpd_req_t *req, ipu_addr_t *ip); // peer address of the request

// Registration wrappers: every URI handler goes through the IP check, the web ones also through the login.
esp_err_t access_register(httpd_handle_t server, const httpd_uri_t *uri);        // login + IP
esp_err_t access_register_public(httpd_handle_t server, const httpd_uri_t *uri); // IP only (static files, captive)
esp_err_t access_init(httpd_handle_t server);                                    // /login, /logout

#endif
