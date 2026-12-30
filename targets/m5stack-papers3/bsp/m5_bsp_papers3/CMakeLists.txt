idf_component_register(
  SRCS
    "src/board.c"
    "src/epd.c"
    "src/sdcard.c"
    "src/bmi270.c"
    "src/bmi270_config.c"
    "src/sensors.c"
    "src/buzzer.c"
  INCLUDE_DIRS "include"
  REQUIRES esp_driver_i2c
  PRIV_REQUIRES esp_driver_gpio esp_lcd esp_timer fatfs sdmmc esp_driver_spi esp_adc esp_driver_ledc
  REQUIRED_IDF_TARGETS esp32s3
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
