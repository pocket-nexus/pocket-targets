idf_component_register(
    SRCS "src/stopwatch_target.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_stopwatch
    REQUIRED_IDF_TARGETS esp32s3
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
