idf_component_register(
    SRCS "src/tab5_target.c"
    INCLUDE_DIRS "include"
    REQUIRES m5_bsp_tab5
    REQUIRED_IDF_TARGETS esp32p4
)
if(COMMAND pocket_strict_warnings)
    pocket_strict_warnings(${COMPONENT_LIB})
endif()
