# The requested profile is available during ESP-IDF's dependency-discovery
# pass, unlike Kconfig. Select exactly one touch component for the build graph.
idf_build_get_property(EEBADGE_BOARD_PROFILE EEBADGE_BOARD_PROFILE)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/eebadge_profile.cmake)
eebadge_select_touch_driver(bsp_touch_req)

set(bsp_peripheral_reqs qmi8658 pcf8563 esp_codec_dev xpowerslib)

idf_component_register(
    SRCS
        "bsp_selftest.c"
        "bsp_i2c.c"
        "bsp_display.c"
        "bsp_button.c"
        "bsp_pmic.cpp"
        "bsp_audio.c"
        "bsp_rtc.c"
        "bsp_imu.c"
        "bsp_display_mask.c"
        "bsp_lvgl_memory.c"
        "bsp_wallpaper_image.c"
        "bsp_wallpaper_animation.c"
        "bsp_wallpaper_animation_core.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "boards"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter esp_lcd_touch lvgl
             ${bsp_touch_req}
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_i2s
                  esp_hw_support esp_timer spi_flash esp_wifi
                  esp_netif esp_event heap eebadge_storage
                  ${bsp_peripheral_reqs}
                  # lwip serves the temporary WiFi connectivity check in
                  # bsp_selftest.c (it also provides esp_ping, which is not a
                  # component of its own); it can go when that block is deleted.
                  lwip wallpaper_animation
    WHOLE_ARCHIVE)
