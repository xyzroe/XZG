idf_component_register(
    SRCS "src/ble_filter.c" "src/ble_scan.c" "src/api_server.c" "src/api_msgs.c" "src/pb.c" "src/frame.c"
         "src/noise.c" "src/entities.c" "src/gatt_nimble.c" "src/proxy.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_common
    PRIV_REQUIRES bt nvs_flash esp_timer esp_hw_support esp_netif mbedtls mdns)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    API_SERVER_MAX_CLIENTS=${CONFIG_ESPHOME_BLE_PROXY_MAX_CLIENTS}
    API_SERVER_TX_CAP=${CONFIG_ESPHOME_BLE_PROXY_TX_QUEUE}
    NOISE_BACKEND_PSA)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
