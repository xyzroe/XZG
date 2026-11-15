idf_component_register(
    INCLUDE_DIRS .
    SRCS 
        main.c 
        mqtt.c 
        api.c
        webserver.c 
        config.c
        uarts.c 
        eth.c
        wifi.c
        utils/fs.c
        utils/common.c
        utils/json.c
        utils/network.c
        const/hw.c
        const/keys.c
)

littlefs_create_partition_image(littlefs ../fs_data FLASH_IN_PROJECT)
