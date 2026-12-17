cmake_minimum_required(VERSION 3.16)
# Standalone migration-bridge project (NOT part of the main firmware build).
# Only legacy-XZG layout A is targeted; see README.md.
# Profile (plan v3 section 2): -DXZG_PROFILE=loader builds the LOADER profile; default = LEGACY_BRIDGE (unchanged).
# Use a separate build dir + sdkconfig for the loader:  idf.py -B build-loader -DXZG_PROFILE=loader -DSDKCONFIG=sdkconfig.loader build
if(XZG_PROFILE STREQUAL "loader")
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.real.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.loader.defaults")
elseif(BRIDGE_REAL_RUN)
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.real.defaults")
else()
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(XZG_PROFILE STREQUAL "loader")
    project(xzg_loader)
    # LOADER size gate: loader slot (candidate 0xE0000, fixed at S3) - 32 KB = 0xD8000. Override with -DLOADER_MAX=<bytes>.
    if(NOT LOADER_MAX)
        set(LOADER_MAX 884736)
    endif()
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
