cmake_minimum_required(VERSION 3.16)
# Standalone migration-bridge project (NOT part of the main firmware build).
# Only legacy-XZG layout A is targeted; see README.md.
if(BRIDGE_REAL_RUN)
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.real.defaults")
else()
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(xzg_bridge)

# CI size gate: the bridge must stay <= 0x100000 (FP_BRIDGE_MAX in main/flash_plan.h; app1 overlap S-0x50000 <= scratch 0xB0000)
add_custom_command(TARGET app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DBIN=${CMAKE_BINARY_DIR}/xzg_bridge.bin -DMAX=1048576 -P ${CMAKE_CURRENT_LIST_DIR}/size_gate.cmake
    VERBATIM)
