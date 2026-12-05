idf_component_register(SRCS "bridge_main.c" "legacy_import.c" "flash_plan.c" "flash_writer.c" "legacy_lfs.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash spi_flash esp_partition app_update bootloader_support esp_rom mbedtls joltwallet__littlefs)
