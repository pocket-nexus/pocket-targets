idf_component_register(
  SRCS "src/orbs_keys.c"
  INCLUDE_DIRS "include"
  REQUIRES pocket_app
  PRIV_REQUIRES m5_bsp_stopwatch esp_driver_gpio
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
