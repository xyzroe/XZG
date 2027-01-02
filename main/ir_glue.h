// Infrared glue: settings (NVS key "irCfg"), pins of the hardware profile, MQTT, discovery, web. Component: xyzroe/xzg_ir_component
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"
#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "mqtt_client.h"

#if CONFIG_XZG_IR
#include "xzg_ir.h"

typedef ir_settings_t IrConfigStruct; // group "irCfg" of settings.c: value at boot, later the last saved one
extern IrConfigStruct irCfg;

void ir_cfg_to_json(const IrConfigStruct *c, cJSON *obj);
void ir_cfg_from_json(IrConfigStruct *c, const cJSON *obj); // absent keys = defaults
void loadIrConfig(IrConfigStruct *c);
esp_err_t saveIrConfig(const IrConfigStruct *c);

void ir_glue_start(void);                         // before mqtt_start(); no pin = presets only, no task
void ir_glue_cfg_json(cJSON *obj);                // current settings (irDuty ...), GET /api?action=0&page=14
bool ir_glue_cfg_save(const cJSON *cfg);          // false = a value is out of range, nothing changed
esp_err_t ir_glue_register(httpd_handle_t server); // /api/ir/*
void ir_glue_mqtt_connected(void);
void ir_glue_mqtt_disconnected(void);
void ir_glue_ha_birth(void);
bool ir_glue_mqtt_data(const esp_mqtt_event_t *ev); // true = consumed (<topic>/ir/..., also in pieces)
#endif
