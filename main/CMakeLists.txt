idf_component_register(
    INCLUDE_DIRS .
    SRCS 
        main.c 
        mqtt.c 
        wg.c
        backup.c
        fsapi.c
        partmgr.c
        api.c
        webserver.c 
        config.c
        uarts.c 
        zb_ctl.c
        chip.c
        zbprobe.c
        access.c
        zb_autodetect.c
        zbprobe_ezsp.c
        zb_bsl_ti.c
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
        bt_proxy_glue.c
        zigbee_glue.c
        zigbee_api.c
        utils/fs.c
        utils/common.c
        utils/json.c
        utils/network.c
        const/keys.c
)

littlefs_create_partition_image(littlefs ../fs_data FLASH_IN_PROJECT)



# Firmware version "YYYYMMDD (git)" = PROJECT_VER from the top-level CMakeLists, overrides const/version.h
target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION="${PROJECT_VER}" XZG_IDF_REV="${XZG_IDF_REV}"
    XZG_COMMIT="${XZG_COMMIT}" XZG_COMMIT_TS=${XZG_COMMIT_TS}UL XZG_FS_REV="${XZG_FS_REV}" XZG_RELEASE_TAG="${XZG_RELEASE_TAG}")
