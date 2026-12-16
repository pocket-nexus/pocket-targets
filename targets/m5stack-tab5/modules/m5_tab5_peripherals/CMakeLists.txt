idf_component_register(
    SRCS "src/peripherals.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_tab5 m5_target_tab5 m5_pocket_app
    PRIV_REQUIRES esp_driver_gpio esp_timer fatfs freertos log vfs
    REQUIRED_IDF_TARGETS esp32p4
)
if(COMMAND m5_strict_warnings)
    m5_strict_warnings(${COMPONENT_LIB})
endif()
