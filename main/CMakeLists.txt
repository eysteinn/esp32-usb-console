idf_component_register(
    SRCS tusb_composite_main.c
    INCLUDE_DIRS .
    REQUIRES console
    PRIV_REQUIRES adcsampler fatfs wear_levelling esp_partition
)
