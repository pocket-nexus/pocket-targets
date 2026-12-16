idf_component_register(
    SRCS "main.c" "pocket_app_slot.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_dma
        esp_driver_ppa
        esp_lcd
        esp_mm
        esp_partition
        esp_timer
        pocket_display_esp_dpi
        pocket_guest_quickjs
        pocket_render_esp_ppa
        pocket_runner
        pocket_runtime
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

if(DEFINED POCKET_PROFILE_EXPORT_DIR AND EXISTS "${POCKET_PROFILE_EXPORT_DIR}/pocket_profile.h")
    target_include_directories(${COMPONENT_LIB} PRIVATE
        "${POCKET_PROFILE_EXPORT_DIR}"
        "${POCKETJS_RUNTIME_HEADERS}"
    )
else()
    pocketjs_profile_header(
        TARGET ${COMPONENT_LIB}
        NAME m5stack_tab5
        HOST_CONFIG "../../pocket.host.config.ts"
    )
endif()
