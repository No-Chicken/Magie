# LVGL 9.5 PPA integration assumes P4's L2 cache. S31 has 64-byte L1
# cache lines; scope the compatibility definition to this component only.
if(CONFIG_IDF_TARGET_ESP32S31 AND CONFIG_LV_USE_PPA)
    if(NOT CONFIG_LV_DRAW_BUF_ALIGN EQUAL CONFIG_CACHE_L1_DCACHE_LINE_SIZE)
        message(FATAL_ERROR "S31 PPA requires LV_DRAW_BUF_ALIGN equal to the L1 cache line")
    endif()
    idf_component_get_property(_lvgl_lib lvgl__lvgl COMPONENT_LIB)
    target_compile_definitions(${_lvgl_lib} PRIVATE
        CONFIG_CACHE_L2_CACHE_LINE_SIZE=${CONFIG_CACHE_L1_DCACHE_LINE_SIZE})
    target_link_libraries(${_lvgl_lib} PRIVATE idf::esp_driver_ppa idf::esp_mm)
endif()
