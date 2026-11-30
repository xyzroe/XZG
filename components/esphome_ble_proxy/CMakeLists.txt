idf_component_register(
    SRCS "src/ble_filter.c" "src/ble_scan.c"
    INCLUDE_DIRS "include" "src"
    REQUIRES bt
    PRIV_REQUIRES nvs_flash esp_timer)
