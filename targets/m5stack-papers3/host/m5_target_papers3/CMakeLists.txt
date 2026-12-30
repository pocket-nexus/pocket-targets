idf_component_register(
  SRCS
    "src/papers3_target.c"
    "src/epd_display.c"
  INCLUDE_DIRS "include"
  REQUIRES m5_bsp_papers3 pocket_runtime
  PRIV_REQUIRES esp_timer freertos heap log
  REQUIRED_IDF_TARGETS esp32s3
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
