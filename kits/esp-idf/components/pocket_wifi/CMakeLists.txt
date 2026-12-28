idf_component_register(
  SRCS "src/wifi.c"
  INCLUDE_DIRS "include"
  REQUIRES pocket_drivers
  PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash log
)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
else()
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
endif()
