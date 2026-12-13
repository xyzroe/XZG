cmake_minimum_required(VERSION 3.16)
# Use the component from the checkout this example lives in (the registry version is used when it is removed).
set(EXTRA_COMPONENT_DIRS "../..")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(xzg_zigbee_minimal)
