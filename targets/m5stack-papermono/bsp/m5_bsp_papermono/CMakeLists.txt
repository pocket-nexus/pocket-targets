idf_component_register(
  SRCS
    "src/board.c"
    "src/epd.c"
    "src/epd_diff.c"
    "src/epd_drive.c"
    "src/epd_panel.c"
    "src/regs.c"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src"
  REQUIRES esp_driver_i2c
  PRIV_REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_spi esp_timer heap log
  REQUIRED_IDF_TARGETS esp32s3
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
# IDF relaxes -Wextra; pocket_app's helper restores the strict set when
# the program uses the shared application host.
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
