idf_component_register(
    SRCS "storage_spiffs.c" "storage_spiffs_reclaim.c" "storage_nvs.c"
    INCLUDE_DIRS "include"
    REQUIRES spiffs nvs_flash esp_partition heap freertos)
