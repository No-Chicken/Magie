# 触摸驱动组件随板型选择，只引入当前板实际需要的驱动。
set(bsp_touch_reqs "")
if(CONFIG_MAGIE_TOUCH_CST820)
    # CST820 is register-compatible with the CST816 family.
    list(APPEND bsp_touch_reqs esp_lcd_touch_cst816s)
endif()

idf_component_register(
    # One file per peripheral, plus bsp_i2c.c / bsp_gpio_isr.c for the bus and ISR service they share.
    SRCS "bsp_i2c.c" "bsp_gpio_isr.c" "bsp_display.c" "bsp_display_direct.c" "bsp_button.c" "bsp_pmic.cpp" "bsp_audio.c" "bsp_audio_codec.c"
         "bsp_rtc.c" "bsp_imu.c" "bsp_app_storage.c" "bsp_power.c" "bsp_haptic.c" "bsp_acc_port.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "boards"
    REQUIRES esp_lcd esp_lcd_co5300 esp_lvgl_adapter esp_lcd_touch lvgl
             ${bsp_touch_reqs}
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_i2s esp_driver_ledc esp_driver_uart esp_driver_usb_serial_jtag
                  esp_hw_support esp_timer esp_partition spi_flash heap esp_pm
                  # Peripheral drivers. All private: none of their types reach
                  # include/bsp_magie.h, which is the point of the wrappers.
                  qmi8658 pcf8563 esp_codec_dev xpowerslib)
