idf_component_register(
    SRCS "src/peripherals.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_tab5 m5_target_tab5 pocket_app
    PRIV_REQUIRES esp_driver_gpio esp_timer fatfs freertos log vfs
    REQUIRED_IDF_TARGETS esp32p4
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
