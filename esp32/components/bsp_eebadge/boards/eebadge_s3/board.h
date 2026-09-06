/*
 * Board profile: eebadge_s3 (Waveshare ESP32-S3-Touch-AMOLED-1.75C).
 *
 * THE single source of truth for this board's pins, geometry and which
 * controllers are fitted. A new board = a new folder like this one + a Kconfig
 * entry; no other file changes. Only BSP implementation modules include this (via the
 * board selector), so nothing above the BSP API ever sees a pin number.
 */
#pragma once

#include "driver/gpio.h"
#include "hal/spi_types.h"

/* ---- Fitted controllers (drive conditional compilation in the BSP) ---- */
#define BOARD_HAS_DISPLAY_CO5300   1
#define BOARD_HAS_TOUCH_CST9217    1
#define BOARD_HAS_IMU_QMI8658A     0
#define BOARD_HAS_RTC_PCF8563      0
#define BOARD_HAS_CODEC_ES8311     0
#define BOARD_HAS_PMIC_AXP2101     0
#define BOARD_HAS_BUTTON           0
#define BOARD_HAS_BUTTON_POWER     0

/* ---- Display geometry ---- */
#define BOARD_LCD_H_RES            (466)
#define BOARD_LCD_V_RES            (466)
#define BOARD_LCD_BITS_PER_PIXEL   (16)   /* RGB565 */
#define BOARD_LCD_BUFFER_HEIGHT       (32)
#define BOARD_LCD_BUFFER_COUNT        (2)
#define BOARD_LCD_SPI_TRANSFER_ROWS   BOARD_LCD_V_RES
#define BOARD_LCD_QSPI_FREQ_HZ        (40 * 1000 * 1000)
#define BOARD_LVGL_TASK_STACK_BYTES   (16384)

/* ---- I2C (shared: touch) ---- */
#define BOARD_I2C_NUM              (1)
#define BOARD_I2C_SDA              (GPIO_NUM_15)
#define BOARD_I2C_SCL              (GPIO_NUM_14)
#define BOARD_I2C_CLK_SPEED_HZ     (400000)
#define BOARD_I2C_ADDR_TOUCH       (0x5A)
#define BOARD_I2C_DEVICES                                  \
    { "Touch CST9217", BOARD_I2C_ADDR_TOUCH, true },

/* ---- LCD: CO5300 over QSPI (SPI2_HOST) ---- */
#define BOARD_LCD_SPI_NUM          (SPI2_HOST)
#define BOARD_LCD_CS               (GPIO_NUM_12)
#define BOARD_LCD_PCLK             (GPIO_NUM_38)
#define BOARD_LCD_DATA0            (GPIO_NUM_4)
#define BOARD_LCD_DATA1            (GPIO_NUM_5)
#define BOARD_LCD_DATA2            (GPIO_NUM_6)
#define BOARD_LCD_DATA3            (GPIO_NUM_7)
#define BOARD_LCD_TE               (GPIO_NUM_13)
#define BOARD_LCD_RST              (GPIO_NUM_1)
#define BOARD_LCD_TRANS_QUEUE_DEPTH   (2)

/* ---- Touch: CST9217 (on the I2C bus above) ---- */
#define BOARD_LCD_TOUCH_RST        (GPIO_NUM_2)
#define BOARD_LCD_TOUCH_INT        (GPIO_NUM_11)
/* Orientation measured for the Waveshare 1.75C touch overlay. */
#define BOARD_LCD_TOUCH_SWAP_XY    (0)
#define BOARD_LCD_TOUCH_MIRROR_X   (1)
#define BOARD_LCD_TOUCH_MIRROR_Y   (1)
