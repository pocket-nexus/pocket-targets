idf_component_register(
    SRCS "src/peripherals.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_sticks3 m5_pocket_app
    PRIV_REQUIRES esp_hw_support esp_timer freertos log nvs_flash
    REQUIRED_IDF_TARGETS esp32s3
)
if(COMMAND m5_strict_warnings)
    m5_strict_warnings(${COMPONENT_LIB})
endif()
