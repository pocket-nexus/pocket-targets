idf_component_register(
    SRCS "src/board.c" "src/display.c" "src/panel_ili9342.c" "src/touch.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_driver_gpio esp_driver_i2c esp_lcd
    PRIV_REQUIRES esp_driver_spi esp_rom freertos heap log
    REQUIRED_IDF_TARGETS esp32s3
)
# The repository warning rule. pocket_strict_warnings comes from pocket_app when
# the program uses it; the BSP itself does not depend on PocketJS.
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
else()
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror
        -Wunused-parameter -Wsign-compare -Wenum-conversion)
endif()
