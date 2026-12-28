idf_component_register(
  SRCS "src/orb_bench_log.c"
  INCLUDE_DIRS "include"
  REQUIRES pocket_app
  PRIV_REQUIRES log
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(COMMAND pocket_strict_warnings)
  pocket_strict_warnings(${COMPONENT_LIB})
endif()
