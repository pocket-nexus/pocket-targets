idf_component_register(
    SRCS "src/peripherals.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_sticks3 pocket_app
    PRIV_REQUIRES esp_hw_support esp_timer freertos log nvs_flash
    REQUIRED_IDF_TARGETS esp32s3
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
