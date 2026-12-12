#pragma once
// Internal helpers shared by handlers/*.c (line D)
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "zb_handlers.h"
#include "../zcl/zb_zcl.h"

typedef struct { const char *name; zb_prop_fn fn; uint16_t cluster; } zb_prop_entry_t;
// keys: '|' separated state keys served by the action (first = primary)
typedef struct { const char *name; zb_action_fn fn; uint16_t cluster; const char *keys; } zb_action_entry_t;

extern const zb_prop_entry_t zb_props_common[], zb_props_tuya[], zb_props_lumi[];
extern const zb_action_entry_t zb_actions_common[], zb_actions_tuya[], zb_actions_lumi[];

// options: d->options[key] then description options[key]
const cJSON *zbh_opt(const zb_device_t *d, const char *key);
const cJSON *zbh_opt_sub(const zb_device_t *d, const char *name, const char *key); // options[name][key]
double zbh_opt_num(const zb_device_t *d, const char *key, double def);
double zbh_opt_sub_num(const zb_device_t *d, const char *name, const char *key, double def);
bool zbh_opt_bool(const zb_device_t *d, const char *key);

// state writers (replace existing key)
void zbh_set_num(cJSON *st, const char *key, double v);  // rounded to 3 decimals
void zbh_set_str(cJSON *st, const char *key, const char *v);
void zbh_set_bool(cJSON *st, const char *key, bool v);

// Calls cb for each numeric attribute record of a report/read-rsp frame with matching id (0xFFFF = any)
typedef void (*zbh_num_cb)(zb_device_t *d, uint16_t attr, double v, const zcl_attr_t *a, cJSON *st);
int zbh_attrs(zb_device_t *d, const uint8_t *zcl, uint16_t len, uint16_t attr, zbh_num_cb cb, cJSON *st);

// TX helpers (cluster specific / write attribute); return 0 on success
int zbh_send_cmd(zb_device_t *d, uint8_t ep, uint16_t cluster, uint16_t manuf, uint8_t cmd, const uint8_t *pl, uint16_t plen);
int zbh_send_write(zb_device_t *d, uint8_t ep, uint16_t cluster, uint16_t manuf, uint16_t attr, uint8_t type, const void *val, uint16_t vlen);
int zbh_send_raw(zb_device_t *d, uint8_t ep, uint16_t cluster, const uint8_t *zcl, uint16_t len);
uint8_t zbh_tsn(void);

// value helpers for actions
int zbh_enum_index(const cJSON *v, const char *const *list); // string in list or number; -1
bool zbh_num(const cJSON *v, double *out);                  // number, numeric string, bool
double zbh_round(double v, int decimals);

// color
void zbh_xy_to_rgb(double x, double y, uint8_t rgb[3]);
void zbh_rgb_to_xy(const uint8_t rgb[3], double *x, double *y);
void zbh_hs_to_rgb(double h /*0..360*/, double s /*0..1*/, uint8_t rgb[3]);
void zbh_rgb_to_hs(const uint8_t rgb[3], double *h, double *s);
