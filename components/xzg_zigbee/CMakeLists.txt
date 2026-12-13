# xzg_zigbee: local Zigbee coordinator (host-side stack for TI Z-Stack and Silicon Labs EZSP radios).
# Sources are compiled only when CONFIG_XZG_ZIGBEE is set; the headers in include/ are always exported.
# The only symbol the host application provides is the optional zb_sse_send (see include/xzg_zigbee_port.h).
set(zb_srcs)
if(CONFIG_XZG_ZIGBEE)
    list(APPEND zb_srcs
        # core + glue
        "src/zb_core.c" "src/zb_glue.c" "src/zb_diag.c" "src/zb_attrs.c" "src/zb_avail.c"
        "core/devdb.c" "core/groups.c" "core/interview.c" "core/zdo.c" "core/zclf.c" "core/network.c"
        "core/zb_trace.c" "core/zb_port_esp.c"
        # transports and radio adapters (Z-Stack MT, EZSP over ASH)
        "transport/zb_tcp.c" "transport/zb_uart.c"
        "adapter/zstack.c" "adapter/mt.c" "adapter/ezsp.c" "adapter/ash.c"
        # device library client
        "library/libclient.c" "library/zb_fmt.c" "library/zb_lru.c"
        # REST API
        "api/zb_http.c"
        # ZCL, property/action handlers, MQTT, discovery (Home Assistant, HOMEd)
        "zcl/zcl.c" "handlers/handlers.c" "handlers/properties_common.c" "handlers/properties_tuya.c"
        "handlers/properties_lumi.c" "handlers/actions_common.c" "handlers/actions_tuya.c" "handlers/actions_lumi.c"
        "mqtt/zb_mqtt.c" "mqtt/disc_ha.c" "mqtt/disc_homed.c")
endif()
idf_component_register(
    SRCS ${zb_srcs}
    WHOLE_ARCHIVE # weak hooks (zb_glue.c, handlers) must be linked although nothing references them strongly
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src" "adapter" "core" "transport" "zcl" "handlers"
    REQUIRES esp_common esp_http_server espressif__cjson
    PRIV_REQUIRES esp_timer esp_http_client esp_driver_uart lwip mbedtls nvs_flash)
