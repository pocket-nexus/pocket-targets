cmake_minimum_required(VERSION 3.22)

if(NOT DEFINED POCKETJS_ROOT OR "${POCKETJS_ROOT}" STREQUAL "")
    if(DEFINED ENV{POCKETJS_ROOT} AND NOT "$ENV{POCKETJS_ROOT}" STREQUAL "")
        set(POCKETJS_ROOT "$ENV{POCKETJS_ROOT}")
    else()
        message(FATAL_ERROR "Set POCKETJS_ROOT to a PocketJS checkout containing platforms/esp-idf")
    endif()
endif()
get_filename_component(POCKETJS_ROOT "${POCKETJS_ROOT}" ABSOLUTE)
set(pocketjs_components "${POCKETJS_ROOT}/platforms/esp-idf")

list(APPEND EXTRA_COMPONENT_DIRS
    "${pocketjs_components}/pocket_runtime"
    "${pocketjs_components}/pocket_guest_quickjs"
    "${pocketjs_components}/pocket_runner"
    "${pocketjs_components}/pocket_render_esp_ppa"
    "${pocketjs_components}/pocket_display_esp_dpi"
)

if(NOT DEFINED POCKETJS_RUST_FROM_SOURCE)
    set(POCKETJS_RUST_FROM_SOURCE ON CACHE BOOL "")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(pocketjs_board_m5stack_tab5)
