idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES bsp_eebadge ui app app_bridge svc gif_player)
