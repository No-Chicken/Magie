# Touch driver follows the selected board profile. Only the driver the board
# actually needs is required, so a profile whose driver component is absent from
# the tree does not break the build for every other profile.
set(bsp_touch_reqs "")
set(bsp_accel_reqs "")
if(IDF_TARGET STREQUAL "esp32s31" OR IDF_TARGET STREQUAL "esp32p4")
    list(APPEND bsp_accel_reqs esp_driver_ppa esp_mm)
endif()
if(CONFIG_EEBADGE_TOUCH_CST9217)
    list(APPEND bsp_touch_reqs esp_lcd_touch_cst9217)
endif()
if(CONFIG_EEBADGE_TOUCH_CST820)
    # CST820 is register-compatible with the CST816 family.
    list(APPEND bsp_touch_reqs esp_lcd_touch_cst816s)
endif()

idf_component_register(
    # One file per peripheral, plus bsp_i2c.c for the bus they share.
    SRCS "bsp_i2c.c" "bsp_display.c" "bsp_button.c" "bsp_pmic.cpp" "bsp_audio.c"
         "bsp_rtc.c" "bsp_imu.c" "bsp_app_storage.c" "bsp_power.c" "bsp_haptic.c" "bsp_gfx.c" "bsp_lvgl_ppa.c" "bsp_diagnostics.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "boards"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter esp_lcd_touch lvgl
             ${bsp_touch_reqs}
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_i2s esp_driver_ledc
                  esp_hw_support esp_timer esp_partition spi_flash heap esp_pm
                  # Peripheral drivers. All private: none of their types reach
                  # include/bsp_eebadge.h, which is the point of the wrappers.
                  qmi8658 pcf8563 esp_codec_dev xpowerslib ${bsp_accel_reqs})
