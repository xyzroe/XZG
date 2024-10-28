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

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(XZG_esp-idf)
