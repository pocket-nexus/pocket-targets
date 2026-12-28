idf_component_register(
  SRCS "src/drivers.c"
  INCLUDE_DIRS "include"
  REQUIRES m5_bsp_papermono pocket_drivers
  PRIV_REQUIRES nvs_flash esp_driver_gpio esp_timer esp_hw_support freertos log
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
