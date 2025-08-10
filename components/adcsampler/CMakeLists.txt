
idf_component_register(SRCS "src/sampler.c"
                       INCLUDE_DIRS "include"
                       WHOLE_ARCHIVE
                       REQUIRES esp_event nvs_flash console esp_common esp_system freertos vfs driver esp_timer)
                      # REQUIRES esp_wifi esp_event nvs_flash console esp_common esp_system freertos vfs newlib driver)


