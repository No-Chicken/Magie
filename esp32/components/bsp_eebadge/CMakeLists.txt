# Touch drivers follow the selected board capability after Kconfig is available.
if(CMAKE_BUILD_EARLY_EXPANSION)
    # Kconfig has not been imported during ESP-IDF's dependency-discovery pass.
    # Declare both candidates so the configured pass can select either one.
    set(bsp_touch_reqs esp_lcd_touch_cst9217 esp_lcd_touch_cst816s)
else()
    set(bsp_touch_reqs "")
    if(CONFIG_EEBADGE_TOUCH_CST9217)
        list(APPEND bsp_touch_reqs esp_lcd_touch_cst9217)
    endif()
    if(CONFIG_EEBADGE_TOUCH_CST820)
        # CST820 is register-compatible with the CST816 family.
        list(APPEND bsp_touch_reqs esp_lcd_touch_cst816s)
    endif()
endif()

idf_component_register(
    SRCS
        "bsp_selftest.c"
        "bsp_eebadge.c"
        "bsp_display_mask.c"
        "bsp_lvgl_memory.c"
        "bsp_wallpaper_image.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "boards"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter esp_lcd_touch lvgl
             ${bsp_touch_reqs}
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi
                  esp_hw_support esp_timer spi_flash nvs_flash esp_wifi
                  esp_netif esp_event heap eebadge_storage
                  # lwip serves the temporary WiFi connectivity check in
                  # bsp_selftest.c (it also provides esp_ping, which is not a
                  # component of its own); it can go when that block is deleted.
                  lwip
    WHOLE_ARCHIVE)
