# web page: web/<name>.html + web/page.css (shared look), gzipped at build time, embedded as <name>.html.gz
function(br_page name)
    idf_build_get_property(python PYTHON)
    set(web "${COMPONENT_DIR}/../web")
    set(gz "${CMAKE_CURRENT_BINARY_DIR}/${name}.html.gz")
    add_custom_command(OUTPUT "${gz}" COMMAND ${python} "${web}/pack.py" "${web}/${name}.html" "${gz}"
        DEPENDS "${web}/${name}.html" "${web}/page.css" "${web}/pack.py" VERBATIM)
    add_custom_target(${name}_page DEPENDS "${gz}")
    target_add_binary_data(${COMPONENT_LIB} "${gz}" BINARY DEPENDS ${name}_page)
endfunction()

if(CONFIG_XZG_LDR_PROFILE_LOADER)
    # LOADER: network + http(s) download + app0 / web FS writer + tiny web server + crash-loop recovery only.
    idf_component_register(SRCS "loader_main.c" "loader_web.c" "loader_install.c" "loader_manifest.c" "net.c" "http_open.c" "manifest.c"
                                "certs.c" "certs_fmt.c"
                           INCLUDE_DIRS "."
                           REQUIRES nvs_flash spi_flash esp_partition app_update bootloader_support mbedtls
                                    esp_netif esp_wifi esp_eth esp_event esp_timer esp_http_client esp_http_server lwip
                                    esp_driver_spi esp_driver_gpio)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BR_CHIP_ID=${CONFIG_IDF_FIRMWARE_CHIP_ID})
    if(DEFINED XZG_RELEASE_BASE)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE "XZG_RELEASE_BASE=\"${XZG_RELEASE_BASE}\"")
    endif()
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u xzg_cores_desc")   # main/xzg_cores.h
    br_page(loader)
    return()
endif()

idf_component_register(SRCS "bridge_main.c" "bridge_core.c" "certs_fmt.c" "legacy_import.c" "legacy_boards.c" "flash_plan.c" "flash_writer.c" "legacy_lfs.c"
                            "manifest.c" "bridge_sm.c" "net.c" "fetch.c" "http_open.c" "web.c" "payload.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_hal_wdt nvs_flash spi_flash esp_partition app_update bootloader_support esp_rom mbedtls joltwallet__littlefs
                                esp_netif esp_wifi esp_eth esp_event esp_timer esp_http_client esp_http_server lwip
                                esp_driver_spi esp_driver_gpio)   # IDF resolves REQUIRES before it knows the profile: list them here too

if(DEFINED XZG_RELEASE_BASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "XZG_RELEASE_BASE=\"${XZG_RELEASE_BASE}\"")
endif()

target_link_libraries(${COMPONENT_LIB} INTERFACE "-u xzg_cores_desc")   # main/xzg_cores.h
br_page(bridge)

# Embedded payload, zlib-compressed at build time (inflated with the ROM tinfl, see payload.c): saves ~20 KB of image.
idf_build_get_property(python PYTHON)
set(zdir "${CMAKE_CURRENT_BINARY_DIR}/zpayload")
set(zouts)
set(P "${COMPONENT_DIR}/../payload")
foreach(src "${P}/bootloader_4mb.bin" "${P}/bootloader_4mb_solo.bin" "${P}/bootloader_8mb.bin" "${P}/bootloader_16mb.bin"
            "${P}/partitions_4mb.bin" "${P}/partitions_8mb.bin" "${P}/partitions_16mb.bin"
            "${COMPONENT_DIR}/../../../websrc/boards/boards.json")
    get_filename_component(name "${src}" NAME)
    set(out "${zdir}/${name}.z")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${zdir}"
        COMMAND ${python} "${COMPONENT_DIR}/../zpack.py" "${src}" "${out}"
        DEPENDS "${src}" "${COMPONENT_DIR}/../zpack.py" VERBATIM)
    list(APPEND zouts "${out}")
endforeach()
add_custom_target(bridge_zpayload DEPENDS ${zouts})
foreach(out ${zouts})
    target_add_binary_data(${COMPONENT_LIB} "${out}" BINARY DEPENDS bridge_zpayload)
endforeach()
