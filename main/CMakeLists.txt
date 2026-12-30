idf_component_register(
    INCLUDE_DIRS .
    SRCS 
        main.c 
        mqtt.c 
        mqtt_stream.c
        wg.c
        backup.c
        ldr_handoff.c
        ../tools/bridge/main/certs_fmt.c
        ../tools/bridge/main/certs.c
        tls_roots.c
        i18n_dl.c
        fsapi.c
        partmgr.c
        api.c
        webserver.c 
        config.c
        settings.c
        uarts.c 
        zb_ctl.c
        chip.c
        access.c
        zb_autodetect.c
        radio_info.c
        radio_events.c
        radio_flash.c
        radio_scan.c
        radio_ops.c
        per.c
        timesync.c
        events.c
        netlog.c
        eth.c
        wifi.c
        captive.c
        board.c
        pins.c
        net_mdns.c
        net6.c
        temp1w.c
        ota.c
        fwupdate.c
        heapdiag.c
        ble_glue.c
        bootgate.c
        ir_glue.c
        zigbee_glue.c
        zigbee_api.c
        automation_glue.c
        automation_api.c
        zbota_api.c
        utils/fs.c
        utils/common.c
        utils/json.c
        utils/network.c
        const/keys.c
)

# Release variant of this image = chip + flash size, e.g. esp32-4mb, esp32s3-16mb (names of the release manifest).
# Empty = local mix with another partition table: no updates from releases.
string(TOLOWER "${CONFIG_ESPTOOLPY_FLASHSIZE}" xzg_flash)
set(XZG_VARIANT "")
if(CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "partitions_${xzg_flash}.csv")
    set(XZG_VARIANT "${IDF_TARGET}-${xzg_flash}")
    if(CONFIG_SPIRAM_MODE_OCT)
        string(APPEND XZG_VARIANT "-octal")   # S3 with octal PSRAM: own image in the release
    endif()
    if(CONFIG_FREERTOS_UNICORE)
        string(APPEND XZG_VARIANT "-solo")   # one CPU core (ESP32-SOLO-1)
    endif()
endif()

littlefs_create_partition_image(littlefs ../fs_data FLASH_IN_PROJECT)



# Firmware version "YYYYMMDD (git)" = PROJECT_VER from the top-level CMakeLists, overrides const/version.h
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${PROJECT_VER}" XZG_IDF_REV="${XZG_IDF_REV}"
    XZG_COMMIT="${XZG_COMMIT}" XZG_COMMIT_TS=${XZG_COMMIT_TS}UL XZG_FS_REV="${XZG_FS_REV}" XZG_RELEASE_TAG="${XZG_RELEASE_TAG}"
    XZG_VARIANT="${XZG_VARIANT}")

target_link_libraries(${COMPONENT_LIB} INTERFACE "-u xzg_cores_desc")   # main.c, see xzg_cores.h

# Release server for tests in the LAN: idf.py -D XZG_RELEASE_BASE=http://<host>:<port> (default in ldr_proto.h)
if(XZG_RELEASE_BASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE XZG_RELEASE_BASE="${XZG_RELEASE_BASE}")
endif()
