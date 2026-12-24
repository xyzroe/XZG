#pragma once
#include "esp_transport.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mqtt_client.h"
#include "zb_mqtt.h"

// Transport for esp_mqtt_client_config_t.network.transport (mqtt://), destroyed with the client. NULL = no memory:
// leave the field empty, the client then makes its own and mqtt_stream_publish() must not be used.
esp_transport_handle_t mqtt_stream_transport(void);
int mqtt_zb_publish_gen(const char *topic, size_t len, int retain, zb_mqtt_gen_fn gen, void *ctx); // mqtt.c
// QoS 0 publish of a payload that gen() produces (zb_mqtt_io_t.pub_gen). <0 = not sent.
int mqtt_stream_publish(esp_mqtt_client_handle_t c, const char *topic, size_t len, int retain, zb_mqtt_gen_fn gen, void *ctx);
