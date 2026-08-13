/*
 * The shared I2C bus.
 *
 * Its own file because no single peripheral owns it: touch, PMIC, RTC, IMU,
 * EEPROM and the codec all sit on it, and whichever of them initializes first
 * has to bring it up. Hence the idempotent init and the private accessor in
 * bsp_private.h -- the handle must never reach a caller above the BSP.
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
        /* The board has external pull-ups on both lines; enabling the internal
           ones too would only weaken the edges. */
        .flags = { .enable_internal_pullup = false },
    };
    return i2c_new_master_bus(&cfg, &s_i2c_handle);
}

i2c_master_bus_handle_t bsp_priv_i2c_bus(void)
{
    return s_i2c_handle;
}
