idf_component_register(
    SRCS
        "src/bmi270.c"
        "src/bmi270_config.c"
        "src/board.c"
        "src/button.c"
        "src/display.c"
        "src/imu.c"
        "src/imu_mpu6886.c"
        "src/ir_nec.c"
        "src/panel_gc9107.c"
        "src/port_a.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_driver_gpio esp_driver_i2c esp_lcd
    PRIV_REQUIRES
        efuse
        esp_adc
        esp_driver_ledc
        esp_driver_rmt
        esp_driver_spi
        esp_driver_uart
        esp_driver_usb_serial_jtag
        freertos
        log
        vfs
    REQUIRED_IDF_TARGETS esp32s3
)
# The repository warning rule (AGENTS.md). pocket_strict_warnings comes from
# pocket_app's project_include.cmake; a program without it gets the plain
# flags, which IDF partly relaxes.
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
else()
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
endif()
