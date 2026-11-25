idf_component_register(
    SRCS "app_debug.c" "app_bridge.c" "app_frame.c" "app_font.c" "app_perf.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event tinyrt_core
    PRIV_REQUIRES esp_timer)
