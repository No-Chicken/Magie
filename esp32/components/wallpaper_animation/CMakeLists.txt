idf_component_register(
    SRCS
        "wallpaper_animation.c"
        "wallpaper_animation_player.c"
        "wallpaper_animation_player_core.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES eebadge_storage heap)
