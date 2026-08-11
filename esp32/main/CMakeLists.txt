idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES bsp_eebadge ui app app_events svc nvs_flash)
