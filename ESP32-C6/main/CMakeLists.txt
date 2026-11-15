idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES display button wifi network nvs_flash esp_event freertos log
)
