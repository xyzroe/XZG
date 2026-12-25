// Infrared glue: settings (NVS key "irCfg"), pins of the hardware profile, MQTT, discovery, web. Component: xyzroe/xzg_ir_component
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include "mqtt_client.h"

#define IR_CFG_KEY "irCfg"

#if CONFIG_XZG_IR
void ir_glue_start(void);                         // before mqtt_start(); no pin = presets only, no task
void ir_glue_cfg_json(cJSON *obj);                // current settings (irDuty ...), GET /api?action=0&page=14
bool ir_glue_cfg_save(const cJSON *cfg);          // false = a value is out of range, nothing changed
esp_err_t ir_glue_register(httpd_handle_t server); // /api/ir/*
void ir_glue_mqtt_connected(void);
void ir_glue_mqtt_disconnected(void);
void ir_glue_ha_birth(void);
bool ir_glue_mqtt_data(const esp_mqtt_event_t *ev); // true = consumed (<topic>/ir/..., also in pieces)
#endif
