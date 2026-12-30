idf_component_register(
  SRCS "src/drivers.c"
  INCLUDE_DIRS "include"
  REQUIRES m5_bsp_papers3 m5_target_papers3 pocket_drivers
  PRIV_REQUIRES freertos log
  REQUIRED_IDF_TARGETS esp32s3
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
