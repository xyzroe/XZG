cmake_minimum_required(VERSION 3.16)
# Standalone migration-bridge project (NOT part of the main firmware build).
# Only legacy-XZG layout A is targeted; see README.md.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(xzg_bridge)
