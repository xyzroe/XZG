idf_component_register(SRCS "bridge_main.c" "legacy_import.c" "legacy_boards.c" "flash_plan.c" "flash_writer.c" "legacy_lfs.c"
                            "manifest.c" "bridge_sm.c" "recovery.c" "net.c" "fetch.c" "web.c"
                       INCLUDE_DIRS "."
                       EMBED_TXTFILES "../../../websrc/boards/boards.json"
                       EMBED_FILES "../payload/bootloader.bin" "../payload/partition_table.bin"
                       REQUIRES esp_hal_wdt nvs_flash spi_flash esp_partition app_update bootloader_support esp_rom mbedtls joltwallet__littlefs
                                esp_netif esp_wifi esp_eth esp_event esp_timer esp_http_client esp_http_server lwip)
