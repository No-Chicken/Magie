/*
 * 共用的 I2C 总线。
 *
 * 单独一个文件，因为它不归任何一个外设所有：触摸、PMIC、RTC、IMU、EEPROM、codec 全都
 * 挂在上面，谁先初始化就得由谁把它拉起来。所以 init 是可重复调用的，而访问器放在
 * bsp_private.h —— 这个句柄绝不能落到 BSP 之上的调用方手里。
 */
#include "esp_err.h"
#include "driver/i2c_master.h"

#include "bsp_private.h"
#include "boards/board_select.h"

static i2c_master_bus_handle_t s_i2c_handle = NULL;

esp_err_t bsp_priv_i2c_init(void)
{
    if (s_i2c_handle) {
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .i2c_port   = BOARD_I2C_NUM,
        /* 板上两条线都有外部上拉；再把内部上拉打开只会让边沿变差。 */
        .flags = { .enable_internal_pullup = false },
    };
    return i2c_new_master_bus(&cfg, &s_i2c_handle);
}

i2c_master_bus_handle_t bsp_priv_i2c_bus(void)
{
    return s_i2c_handle;
}
