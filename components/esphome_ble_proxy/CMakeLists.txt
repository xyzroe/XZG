idf_component_register(
    SRCS "src/ble_filter.c" "src/ble_scan.c" "src/api_server.c" "src/api_msgs.c" "src/pb.c" "src/frame.c" "src/noise.c"
         "src/entities.c" "src/gatt_nimble.c"
    INCLUDE_DIRS "include" "src"
    REQUIRES bt
    PRIV_REQUIRES nvs_flash esp_timer mbedtls)
# Same struct layout for the component and for the glue (api_server_t is heap allocated by the glue)
target_compile_definitions(${COMPONENT_LIB} PUBLIC API_SERVER_MAX_CLIENTS=2 API_SERVER_TX_CAP=3072)
target_compile_definitions(${COMPONENT_LIB} PRIVATE NOISE_BACKEND_PSA)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
target_compile_definitions(${COMPONENT_LIB} PRIVATE noise_init=xzg_noise_init)
