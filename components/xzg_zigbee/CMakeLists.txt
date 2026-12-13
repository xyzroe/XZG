# Contracts: docs/ZIGBEE_INTERFACES.md. Sources are built only with CONFIG_XZG_ZIGBEE (S3 only).
# Each work line appends its files ONLY to its own list below (see §7 ownership).
set(zb_srcs)
if(CONFIG_XZG_ZIGBEE)
    list(APPEND zb_srcs "src/zb_core.c" "src/zb_glue.c" "src/zb_diag.c" "src/zb_attrs.c" "src/zb_avail.c")                    # line A + integration glue
    list(APPEND zb_srcs "transport/zb_tcp.c" "transport/zb_uart.c")        # line A
    list(APPEND zb_srcs "adapter/zstack.c" "adapter/mt.c" "adapter/ezsp.c" "adapter/ash.c") # line A (EZSP reuses the ASH primitives of main/utils/radio_parse.h)
    list(APPEND zb_srcs "core/devdb.c" "core/groups.c" "core/interview.c" "core/zdo.c" "core/zclf.c" "core/network.c" "core/zb_trace.c" "core/zb_port_esp.c") # line A
    list(APPEND zb_srcs "library/libclient.c" "library/zb_fmt.c" "library/zb_lru.c") # line B
    list(APPEND zb_srcs "api/zb_http.c")                                   # line C
    list(APPEND zb_srcs "zcl/zcl.c" "handlers/handlers.c" "handlers/properties_common.c" "handlers/properties_tuya.c" "handlers/properties_lumi.c" "handlers/actions_common.c" "handlers/actions_tuya.c" "handlers/actions_lumi.c" "mqtt/zb_mqtt.c") # line D
    list(APPEND zb_srcs "mqtt/disc_ha.c")                                  # line E
    list(APPEND zb_srcs "mqtt/disc_homed.c")                                # stage 6: HOMEd discovery
endif()
idf_component_register(
    SRCS ${zb_srcs}
    WHOLE_ARCHIVE # weak hooks (zb_glue.c, handlers) must be linked although nothing references them strongly
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src" "adapter" "core" "transport" "zcl" "handlers"
    REQUIRES esp_common esp_http_server espressif__cjson
    PRIV_REQUIRES esp_timer esp_http_client esp_driver_uart lwip mbedtls nvs_flash main)
