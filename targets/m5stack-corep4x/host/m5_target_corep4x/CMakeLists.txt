idf_component_register(
    SRCS "src/corep4x_target.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_corep4x
    REQUIRED_IDF_TARGETS esp32p4
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
