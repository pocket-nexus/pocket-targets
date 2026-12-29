idf_component_register(
  SRCS "src/bus.c" "src/wires.c"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES esp_adc esp_driver_gpio esp_driver_i2c esp_driver_ledc
                esp_driver_rmt esp_rom esp_timer freertos heap log
                pocket_guest_quickjs
)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
else()
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
endif()
