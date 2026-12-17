idf_component_register(
    SRCS "src/atoms3_device.c" "src/peripherals.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES m5_bsp_atoms3 pocket_app
    PRIV_REQUIRES esp_event esp_hw_support esp_netif esp_timer esp_wifi log nvs_flash
    REQUIRED_IDF_TARGETS esp32s3
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
