idf_component_register(
    SRCS "sh1107.c" "sh1107_font.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_spi
             esp_driver_gpio
             freertos
             log
)
