idf_component_register(
  SRCS "src/wifi.c" "src/websocket.c" "src/inbox.c"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src"
  REQUIRES pocket_drivers
  PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash lwip tcp_transport http_parser
                mbedtls heap freertos log espressif__esp_websocket_client
)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
else()
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
endif()
