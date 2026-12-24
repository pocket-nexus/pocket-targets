idf_component_register(
  SRCS
    "src/audio.c"
    "src/board.c"
    "src/display.c"
    "src/imu.c"
    "src/power.c"
    "src/st77916.c"
    "src/touch.c"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src"
  REQUIRES esp_driver_i2c esp_driver_gpio esp_lcd
  PRIV_REQUIRES esp_driver_spi esp_driver_ledc esp_driver_i2s esp_adc esp_timer
  REQUIRED_IDF_TARGETS esp32s3
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
# IDF relaxes -Wextra; pocket_app's helper restores the strict set when
# the program uses the shared application host.
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
