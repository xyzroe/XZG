cmake_minimum_required(VERSION 3.16)
# Standalone migration-bridge project (NOT part of the main firmware build).
# Only legacy-XZG layout A is targeted; see README.md.
# -DXZG_PROFILE=loader builds the LOADER profile (esp32 and esp32s3): use build_loader.sh. Default = LEGACY_BRIDGE (esp32).
if(XZG_PROFILE STREQUAL "loader")
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.real.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.loader.defaults")
elseif(BRIDGE_REAL_RUN)
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.real.defaults")
else()
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(XZG_PROFILE STREQUAL "loader" AND IDF_TARGET)
    idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_CURRENT_LIST_DIR}/dependencies.loader.${IDF_TARGET}.lock")
endif()
if(XZG_PROFILE STREQUAL "loader")
    project(xzg_loader)
    # size gate: 90 % of the loader slot (XZG_LOADER_SIZE 0xC0000 in main/xzg_parts.h). The slot cannot grow over the air.
    set(LOADER_MAX 707788)
    add_custom_command(TARGET app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -DBIN=${CMAKE_BINARY_DIR}/xzg_loader.bin -DMAX=${LOADER_MAX} -DWHAT=loader -P ${CMAKE_CURRENT_LIST_DIR}/size_gate.cmake
        VERBATIM)
    return()
endif()
project(xzg_bridge)

# CI size gate: the bridge must stay <= 0x100000 (FP_BRIDGE_MAX in main/flash_plan.h; app1 overlap S-0x50000 <= scratch 0xB0000)
add_custom_command(TARGET app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DBIN=${CMAKE_BINARY_DIR}/xzg_bridge.bin -DMAX=1048576 -P ${CMAKE_CURRENT_LIST_DIR}/size_gate.cmake
    VERBATIM)
