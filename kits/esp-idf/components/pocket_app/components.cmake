# Component discovery for a program that embeds its application through
# pocket_app. Include it from the project CMakeLists.txt after IDF's
# project.cmake and before project():
#
#   cmake_minimum_required(VERSION 3.22)
#   include($ENV{IDF_PATH}/tools/cmake/project.cmake)
#   include("<autolink>/autolink.cmake")   # Bare mode: from pocket-targets-sync
#   include("<path>/pocket_app/components.cmake")
#   project(<name>)
#
# Resolves POCKETJS_ROOT from `-DPOCKETJS_ROOT=...`, `$ENV{POCKETJS_ROOT}`, the
# POCKETJS_ROOT that pocket-targets-sync writes into autolink.cmake, or a
# PocketJS checkout at `$ENV{POCKETJS_FRAMEWORK_ROOT}`,
# `node_modules/@pocketjs/framework` or `../pocketjs` beside @pocketjs/targets.
# Reads CONFIG_POCKET_APP_MODE_* from sdkconfig or sdkconfig.defaults because
# IDF resolves component requirements before loading Kconfig values.
include_guard(GLOBAL)

get_filename_component(POCKET_APP_DIR "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(POCKET_APP_TARGETS_DIR "${POCKET_APP_DIR}/../../../.." ABSOLUTE)

if(DEFINED POCKETJS_ROOT AND EXISTS "${POCKETJS_ROOT}/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "${POCKETJS_ROOT}" ABSOLUTE)
elseif(DEFINED ENV{POCKETJS_ROOT} AND EXISTS "$ENV{POCKETJS_ROOT}/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "$ENV{POCKETJS_ROOT}" ABSOLUTE)
elseif(DEFINED ENV{POCKETJS_FRAMEWORK_ROOT} AND EXISTS "$ENV{POCKETJS_FRAMEWORK_ROOT}/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "$ENV{POCKETJS_FRAMEWORK_ROOT}" ABSOLUTE)
elseif(EXISTS "${CMAKE_SOURCE_DIR}/node_modules/@pocketjs/framework/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "${CMAKE_SOURCE_DIR}/node_modules/@pocketjs/framework" REALPATH)
elseif(EXISTS "${POCKET_APP_TARGETS_DIR}/node_modules/@pocketjs/framework/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "${POCKET_APP_TARGETS_DIR}/node_modules/@pocketjs/framework" REALPATH)
elseif(EXISTS "${POCKET_APP_TARGETS_DIR}/../pocketjs/platforms/esp-idf/pocket_runtime")
    get_filename_component(POCKET_APP_POCKETJS_DIR "${POCKET_APP_TARGETS_DIR}/../pocketjs" ABSOLUTE)
else()
    message(FATAL_ERROR "pocket_app: unable to locate PocketJS (platforms/esp-idf/pocket_runtime). Run pocket-targets-sync and include its autolink.cmake before this file, or pass -DPOCKETJS_ROOT=/path/to/pocketjs.")
endif()

function(_pocket_app_mode_from file out)
    if(NOT EXISTS "${file}")
        return()
    endif()
    file(STRINGS "${file}" lines REGEX "^(# )?CONFIG_POCKET_APP_MODE_(JS|AOT)")
    foreach(line IN LISTS lines)
        if(line MATCHES "^CONFIG_POCKET_APP_MODE_(JS|AOT)=y")
            set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
        elseif(line MATCHES "^# CONFIG_POCKET_APP_MODE_AOT is not set" AND NOT ${out})
            set(${out} JS PARENT_SCOPE)
        endif()
    endforeach()
endfunction()

function(_pocket_app_resolve_mode out)
    set(target "${IDF_TARGET}")
    if(NOT target AND DEFINED ENV{IDF_TARGET})
        set(target "$ENV{IDF_TARGET}")
    endif()
    if(SDKCONFIG)
        get_filename_component(sdkconfig "${SDKCONFIG}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    else()
        set(sdkconfig "${CMAKE_SOURCE_DIR}/sdkconfig")
    endif()
    set(mode "")
    if(EXISTS "${sdkconfig}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sdkconfig}")
        _pocket_app_mode_from("${sdkconfig}" mode)
    else()
        if(SDKCONFIG_DEFAULTS)
            set(defaults ${SDKCONFIG_DEFAULTS})
        elseif(DEFINED ENV{SDKCONFIG_DEFAULTS})
            set(defaults $ENV{SDKCONFIG_DEFAULTS})
        else()
            set(defaults sdkconfig.defaults)
        endif()
        foreach(file IN LISTS defaults)
            get_filename_component(file "${file}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
            # Later files override earlier ones, as in IDF's own merge.
            _pocket_app_mode_from("${file}" mode)
            if(target)
                _pocket_app_mode_from("${file}.${target}" mode)
            endif()
        endforeach()
    endif()
    if(NOT mode)
        set(mode JS)
    endif()
    set(${out} "${mode}" PARENT_SCOPE)
endfunction()

_pocket_app_resolve_mode(POCKET_APP_MODE)
idf_build_set_property(POCKET_APP_MODE "${POCKET_APP_MODE}")
message(STATUS "pocket_app: ${POCKET_APP_MODE} mode (pocketjs=${POCKET_APP_POCKETJS_DIR})")

set(pocket_app_target "${IDF_TARGET}")
if(NOT pocket_app_target AND DEFINED ENV{IDF_TARGET})
    set(pocket_app_target "$ENV{IDF_TARGET}")
endif()

set(pocket_app_components "${POCKET_APP_POCKETJS_DIR}/platforms/esp-idf")
list(APPEND EXTRA_COMPONENT_DIRS
    "${POCKET_APP_DIR}"
    "${pocket_app_components}/pocket_runtime"
    "${pocket_app_components}/pocket_display_esp_lcd"
    "${pocket_app_components}/pocket_input_gpio"
    "${pocket_app_components}/pocket_input_touch")
if(pocket_app_target STREQUAL "esp32p4")
    list(APPEND EXTRA_COMPONENT_DIRS
        "${pocket_app_components}/pocket_display_esp_dpi"
        "${pocket_app_components}/pocket_render_esp_ppa")
endif()

if(NOT DEFINED POCKETJS_CLI AND EXISTS "${POCKET_APP_POCKETJS_DIR}/tools/cli/bin.mjs")
    set(POCKETJS_CLI "${POCKET_APP_POCKETJS_DIR}/tools/cli/bin.mjs" CACHE FILEPATH "Pocket CLI")
endif()

if(POCKET_APP_MODE STREQUAL "AOT")
    # pocket_runtime links the application library in place of its default
    # archive; its hooks (pocket_host_alloc, ...) serve the library's
    # allocator and panic handler. pocket_app() builds the library to this
    # path; the placeholder is an empty archive until the first build.
    set(POCKET_APP_AOT_ARCHIVE "${CMAKE_BINARY_DIR}/pocket_app_aot/libpocket_aot_app.a")
    if(NOT EXISTS "${POCKET_APP_AOT_ARCHIVE}")
        file(WRITE "${POCKET_APP_AOT_ARCHIVE}" "!<arch>\n")
    endif()
    set(POCKETJS_RUST_FROM_SOURCE OFF)
    set(POCKET_RUNTIME_ARCHIVE "${POCKET_APP_AOT_ARCHIVE}")
else()
    list(APPEND EXTRA_COMPONENT_DIRS "${pocket_app_components}/pocket_guest_quickjs")
    if(NOT DEFINED POCKETJS_RUST_FROM_SOURCE AND NOT POCKET_RUNTIME_ARCHIVE)
        set(POCKETJS_RUST_FROM_SOURCE ON CACHE BOOL "Build the PocketJS runtime archive from source")
    endif()
    if(NOT DEFINED POCKETJS_CARGO AND pocket_app_target STREQUAL "esp32s3"
       AND EXISTS "$ENV{HOME}/.rustup/toolchains/esp/bin/cargo")
        set(POCKETJS_CARGO "$ENV{HOME}/.rustup/toolchains/esp/bin/cargo" CACHE FILEPATH "Cargo of the Xtensa toolchain")
    endif()
endif()
unset(pocket_app_components)
unset(pocket_app_target)
