idf_component_register(
    SRCS "display.c"
    INCLUDE_DIRS "include"
    REQUIRES sh1107
             freertos
             log
)
