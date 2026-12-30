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
# CI release builds set XZG_VERSION_DATE to the release tag (YYYYMMDD or YYYYMMDD.N) and XZG_RELEASE_TAG to the tag itself.
if(DEFINED ENV{XZG_VERSION_DATE} AND NOT "$ENV{XZG_VERSION_DATE}" STREQUAL "")
    set(XZG_BUILD_DATE "$ENV{XZG_VERSION_DATE}")
else()
    string(TIMESTAMP XZG_BUILD_DATE "%Y%m%d")
endif()
# "-dirty" = tracked files modified (a build itself modifies none: the web tools are installed with "npm ci")
execute_process(COMMAND git rev-parse --short=7 HEAD
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} OUTPUT_VARIABLE XZG_GIT_REV OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
execute_process(COMMAND git status --porcelain --untracked-files=no WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_TREE_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT XZG_GIT_REV)
    set(XZG_GIT_REV "nogit")
elseif(XZG_TREE_DIRTY)
    set(XZG_GIT_REV "${XZG_GIT_REV}-dirty")
endif()
set(PROJECT_VER "${XZG_BUILD_DATE} (${XZG_GIT_REV})")
# ESP-IDF checkout commit for the detailed IDF version
execute_process(COMMAND git -C $ENV{IDF_PATH} rev-parse --short=7 HEAD
                OUTPUT_VARIABLE XZG_IDF_REV OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

# Update metadata (docs/OTA_UPDATE.md): commit identity, commit time, FS revision (last commit touching websrc/), release tag
execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git show -s --format=%ct HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_COMMIT_TS OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git show -s --format=%cd --date=format:%Y%m%d HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_COMMIT_DATE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git log -1 --format=%h --abbrev=7 -- websrc WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_FS_REV OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git status --porcelain -- websrc WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_WEB_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT XZG_COMMIT)
    set(XZG_COMMIT "nogit")
    set(XZG_COMMIT_TS "0")
    set(XZG_COMMIT_DATE "00000000")
    set(XZG_FS_REV "nogit")
endif()
if(NOT XZG_COMMIT_TS)
    set(XZG_COMMIT_TS "0")
endif()
if(XZG_TREE_DIRTY)
    set(XZG_COMMIT "${XZG_COMMIT}-dirty")
endif()
if(XZG_WEB_DIRTY)
    set(XZG_FS_REV "${XZG_FS_REV}-dirty")
endif()
if(DEFINED ENV{XZG_RELEASE_TAG} AND NOT "$ENV{XZG_RELEASE_TAG}" STREQUAL "")
    set(XZG_RELEASE_TAG "$ENV{XZG_RELEASE_TAG}")
else()
    set(XZG_RELEASE_TAG "v${XZG_COMMIT_DATE}-${XZG_COMMIT}")
endif()
# FS image revision marker, read at runtime (fwupdate.c); written after the web build above, picked up by the littlefs image
file(MAKE_DIRECTORY ${CMAKE_SOURCE_DIR}/fs_data)
file(WRITE ${CMAKE_SOURCE_DIR}/fs_data/fsrev.txt "${XZG_FS_REV}")
# Re-run cmake (refresh the version string) when the commit or the dirty state changes. A commit moves the branch
# ref, not HEAD, and in a git worktree .git is a file: ask git for the real paths (HEAD, the current branch ref,
# packed-refs) instead of watching ${CMAKE_SOURCE_DIR}/.git/HEAD, which never changed or did not exist.
execute_process(COMMAND git symbolic-ref -q HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                OUTPUT_VARIABLE XZG_GIT_REF OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
foreach(_xzg_gp HEAD packed-refs ${XZG_GIT_REF})
    execute_process(COMMAND git rev-parse --path-format=absolute --git-path ${_xzg_gp} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE _xzg_gf OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_xzg_gf AND EXISTS "${_xzg_gf}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_xzg_gf}")
    endif()
endforeach()

# Minimal build (tools/build_variant.sh <variant>-minimal sets XZG_NO_COORDINATOR=1): the component manager skips
# xzg_zigbee_coordinator (rule in main/idf_component.yml), only xzg_radio_component is fetched. The rule needs the variable
# to exist, so a plain `idf.py build` gets 0 (full build).
if(NOT DEFINED ENV{XZG_NO_COORDINATOR})
    set(ENV{XZG_NO_COORDINATOR} 0)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# tools/build_variant.sh gives every build its own copy of dependencies.lock (seeded from the tracked pins), so a build never touches the tracked file
if(XZG_DEPS_LOCK)
    idf_build_set_property(DEPENDENCIES_LOCK "${XZG_DEPS_LOCK}")
endif()

project(XZG_esp-idf)

# IDF flashes the app to the factory slot when the table has one, but that slot belongs to the loader (docs/PARTITIONS.md).
# Move the app of flash, app-flash, merge-bin and flasher_args.json to app0.
partition_table_get_partition_info(xzg_factory "--partition-boot-default" "offset")
partition_table_get_partition_info(xzg_app0 "--partition-name app0" "offset")
if(NOT xzg_app0)
    message(FATAL_ERROR "partition table without app0")
endif()
foreach(tgt flash app-flash)
    foreach(prop FLASH_FILE FLASH_ENTRY IMAGES)
        get_target_property(v ${tgt} ${prop})
        string(REGEX REPLACE "(^|[^0-9a-fx])${xzg_factory}([^0-9a-f])" "\\1${xzg_app0}\\2" v "${v}")
        set_target_properties(${tgt} PROPERTIES ${prop} "${v}")
    endforeach()
endforeach()
