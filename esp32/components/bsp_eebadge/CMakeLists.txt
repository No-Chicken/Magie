idf_component_register(
    SRCS
        "bsp_eebadge.c"
        "bsp_display_mask.c"
        "bsp_lvgl_memory.c"
        "bsp_wallpaper_image.c"
        "bsp_wallpaper_animation.c"
        "bsp_wallpaper_animation_core.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "boards"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter esp_lcd_touch esp_lcd_touch_cst9217 lvgl
    PRIV_REQUIRES
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_spi
        esp_timer
        heap
        eebadge_storage
        wallpaper_animation
    WHOLE_ARCHIVE)
