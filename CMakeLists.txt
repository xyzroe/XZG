# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following пять lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)

execute_process(
    COMMAND ${CMAKE_COMMAND} -E echo "Running pre-build script..."
    COMMAND ${CMAKE_COMMAND} -E env python ${CMAKE_SOURCE_DIR}/tools/web/build_html.py
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# One firmware version string everywhere (web root, firmware slots, mDNS, backup): "YYYYMMDD (<git short>[-dirty])".
# Set before project(): it becomes the app description version shown in the slot list and is also the VERSION macro.
string(TIMESTAMP XZG_BUILD_DATE "%Y%m%d")
execute_process(COMMAND git describe --always --dirty --abbrev=7 --exclude "*"
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} OUTPUT_VARIABLE XZG_GIT_REV OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
if(NOT XZG_GIT_REV)
    set(XZG_GIT_REV "nogit")
endif()
set(PROJECT_VER "${XZG_BUILD_DATE} (${XZG_GIT_REV})")
# ESP-IDF checkout commit for the detailed IDF version
execute_process(COMMAND git -C $ENV{IDF_PATH} rev-parse --short=7 HEAD
                OUTPUT_VARIABLE XZG_IDF_REV OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(XZG_esp-idf)
