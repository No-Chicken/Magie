idf_component_register(SRCS "probe.c"
    INCLUDE_DIRS "." "../fixtures"
    REQUIRES probe_wamr esp_timer esp_system)
