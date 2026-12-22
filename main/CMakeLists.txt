idf_component_register(
    INCLUDE_DIRS .
    SRCS 
        main.c 
        mqtt.c 
        mqtt_stream.c
        wg.c
        backup.c
        ldr_handoff.c
        fsapi.c
        partmgr.c
        api.c
        webserver.c 
        config.c
        uarts.c 
        zb_ctl.c
        chip.c
        access.c
        zb_autodetect.c
        radio_info.c
        mtproxy.c
        wsbridge.c
        mtbridge.c
        per.c
        timesync.c
        events.c
        netlog.c
        eth.c
        wifi.c
        captive.c
        board.c
        net_mdns.c
        temp1w.c
        ota.c
        fwupdate.c
        heapdiag.c
        bt_proxy_glue.c
        zigbee_glue.c
        zigbee_api.c
        utils/fs.c
        utils/common.c
        utils/json.c
        utils/network.c
        const/keys.c
)

# Release variant of this image (names of .github/workflows/release.yml); empty = local mix, no updates from releases
set(XZG_VARIANT "")
if(NOT CONFIG_XZG_ZIGBEE)
    if(IDF_TARGET STREQUAL "esp32" AND CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "partitions.csv")
        set(XZG_VARIANT "esp32")
    endif()
elseif(CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "partitions_4mb_zb.csv")
    set(XZG_VARIANT "esp32-zb4mb")
elseif(CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "partitions_8mb_esp32_zb.csv")
    set(XZG_VARIANT "esp32-zb8mb")
elseif(IDF_TARGET STREQUAL "esp32s3")
    set(XZG_VARIANT "esp32s3-zb")
endif()

littlefs_create_partition_image(littlefs ../fs_data FLASH_IN_PROJECT)



# Firmware version "YYYYMMDD (git)" = PROJECT_VER from the top-level CMakeLists, overrides const/version.h
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${PROJECT_VER}" XZG_IDF_REV="${XZG_IDF_REV}"
    XZG_COMMIT="${XZG_COMMIT}" XZG_COMMIT_TS=${XZG_COMMIT_TS}UL XZG_FS_REV="${XZG_FS_REV}" XZG_RELEASE_TAG="${XZG_RELEASE_TAG}"
    XZG_VARIANT="${XZG_VARIANT}")
