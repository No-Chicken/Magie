/*
 * Board profile: eebadge_v1 (电子挂坠项目 V1.0, SCH_Schematic1_2026-08-08).
 *
 * THE single source of truth for this board's pins, geometry and which
 * controllers are fitted. Only bsp_eebadge.c includes this (via the board
 * selector), so nothing above the BSP API ever sees a pin number.
 *
 * Hardware: ESP32-S3R8 (8 MB octal PSRAM) + W25Q128 (16 MB flash),
 * CO5300 466x466 AMOLED over QSPI, CST820 touch, AXP2101 PMIC,
 * PCF8563 RTC, QMI8658A IMU, BL24C02 EEPROM, ES8311 codec + NS4150B amp.
 *
 * microSD nets exist on the schematic but are annotated "IO不够" (not enough
 * IO) and carry no GPIO assignment, so no SD pins are defined here.
 */
#pragma once

#include "driver/gpio.h"
#include "driver/i2s_types.h"
#include "hal/spi_types.h"

/* ---- Fitted controllers (drive conditional compilation in the BSP) ---- */
#define BOARD_HAS_DISPLAY_CO5300   1
#define BOARD_HAS_TOUCH_CST820     1
#define BOARD_HAS_IMU_QMI8658A     1
#define BOARD_HAS_RTC_PCF8563      1
#define BOARD_HAS_CODEC_ES8311     1
#define BOARD_HAS_PMIC_AXP2101     1
#define BOARD_HAS_BUTTON           1

/* ---- Display geometry ---- */
#define BOARD_LCD_H_RES            (466)
#define BOARD_LCD_V_RES            (466)
#define BOARD_LCD_BITS_PER_PIXEL   (16)   /* RGB565 */

/* ---- I2C (shared bus: touch, PMIC, RTC, IMU, EEPROM, audio codec) ---- */
#define BOARD_I2C_NUM              (0)
#define BOARD_I2C_SDA              (GPIO_NUM_18)
#define BOARD_I2C_SCL              (GPIO_NUM_17)
#define BOARD_I2C_CLK_SPEED_HZ     (400000)

/* 7-bit addresses of every device strapped onto the bus above. Used by the
 * hardware self-test to tell "device missing" from "bus dead". */
#define BOARD_I2C_ADDR_TOUCH       (0x15)  /* CST820                        */
#define BOARD_I2C_ADDR_PMIC        (0x34)  /* AXP2101                       */
#define BOARD_I2C_ADDR_CODEC       (0x18)  /* ES8311 (ES8311_ADD strap = 0) */
#define BOARD_I2C_ADDR_EEPROM      (0x50)  /* BL24C02F                      */
#define BOARD_I2C_ADDR_RTC         (0x51)  /* PCF8563TS                     */
#define BOARD_I2C_ADDR_IMU         (0x6B)  /* QMI8658A, SA0 high (scan: 0x6B) */

/*
 * Expected-device table for the self-test, as { name, addr, required }.
 * Every address here answered a bare probe on real hardware, so all of them are
 * required -- including the touch controller: this CST820 does keep its I2C
 * block alive when idle, whatever the datasheet allows.
 */
#define BOARD_I2C_DEVICES                                  \
    { "PMIC AXP2101",   BOARD_I2C_ADDR_PMIC,   true  },    \
    { "Codec ES8311",   BOARD_I2C_ADDR_CODEC,  true  },    \
    { "EEPROM BL24C02", BOARD_I2C_ADDR_EEPROM, true  },    \
    { "RTC PCF8563",    BOARD_I2C_ADDR_RTC,    true  },    \
    { "IMU QMI8658A",   BOARD_I2C_ADDR_IMU,    true  },    \
    { "Touch CST820",   BOARD_I2C_ADDR_TOUCH,  true  },

/* ---- LCD: CO5300 over QSPI (SPI2_HOST) ---- */
#define BOARD_LCD_SPI_NUM          (SPI2_HOST)
#define BOARD_LCD_CS               (GPIO_NUM_15)
#define BOARD_LCD_PCLK             (GPIO_NUM_12)
#define BOARD_LCD_DATA0            (GPIO_NUM_14)
#define BOARD_LCD_DATA1            (GPIO_NUM_13)
#define BOARD_LCD_DATA2            (GPIO_NUM_10)
#define BOARD_LCD_DATA3            (GPIO_NUM_11)
#define BOARD_LCD_RST              (GPIO_NUM_16)
#define BOARD_LCD_TE               (GPIO_NUM_9)   /* tearing effect; see BSP_LCD_TEAR_TE_SYNC */
#define BOARD_LCD_TRANS_QUEUE_DEPTH (10)

/* ---- Touch: CST820 (on the I2C bus above) ---- */
#define BOARD_LCD_TOUCH_RST        (GPIO_NUM_38)
#define BOARD_LCD_TOUCH_INT        (GPIO_NUM_21)
/* Orientation of the touch panel relative to the display. The CST820 reports
   coordinates in its own frame; esp_lcd_touch maps them into the panel's by
   applying mirror_x, then mirror_y, then swap_xy.
   All three are off: the raw CST820 frame is taken as-is. Needs confirming by
   tapping known points -- if taps land vertically inverted, set mirror_y. */
#define BOARD_LCD_TOUCH_SWAP_XY    (0)
#define BOARD_LCD_TOUCH_MIRROR_X   (0)
#define BOARD_LCD_TOUCH_MIRROR_Y   (0)

/* ---- Misc ---- */
#define BOARD_LED_GPIO             (GPIO_NUM_2)

/*
 * User key SW1 ("Key1" on schematic p.1, drawn on p.6). Wired to GPIO0 with a
 * 10K pull-up (R39) to 3V3 and an RC debounce cap (C60), so it reads low while
 * held. GPIO0 is a strapping pin but is only sampled at reset -- driving it as a
 * plain input afterwards is fine.
 *
 * The board's other button, SW2, pulls the AXP2101's PWRON pin low through a
 * 510R resistor. It never reaches the ESP32, so the BSP cannot see it; its press
 * events would have to come from the PMIC's interrupt, which this BSP does not
 * use (see BOARD_PMIC_IRQ_GPIO).
 */
#define BOARD_BUTTON_GPIO          (GPIO_NUM_0)
#define BOARD_BUTTON_ACTIVE_LEVEL  (0)

/*
 * AXP2101 IRQ. The net is real (schematic p.3: PMIC_IRQ -> GPIO45), but the BSP
 * does not install a handler on it: the pinned XPowersLib version returns
 * getIrqStatus() with INTSTS1 and INTSTS3 swapped, so every isXxxIrq() built on
 * top of it decodes garbage. PMIC state is polled instead. Once the fix lands in
 * a released version (upstream commit d6997586, unreleased as of 2026-08-13),
 * bump cube32esp/xpowerslib and this pin can become an interrupt source.
 */
#define BOARD_PMIC_IRQ_GPIO        (GPIO_NUM_45)

/* The IMU's INT1/INT2 and the RTC's INT carry no net on the schematic -- both
 * parts are polled, and the RTC alarm cannot wake the system. */
#define BOARD_IMU_INT              (GPIO_NUM_NC)
#define BOARD_RTC_INT              (GPIO_NUM_NC)

/* ---- Audio: ES8311 over I2S (codec control is on the I2C bus above) ----
 * Checked against the ESP32 pin table on schematic p.3 (2026-08-13): four of
 * these six were wrong before -- BCLK/WS/DIN/DOUT were 5/7/6/8. */
#define BOARD_I2S_NUM              (I2S_NUM_0)
#define BOARD_I2S_MCLK             (GPIO_NUM_4)   /* I2S_MCK                */
#define BOARD_I2S_BCLK             (GPIO_NUM_8)   /* I2S_BCK                */
#define BOARD_I2S_WS               (GPIO_NUM_6)   /* I2S_WS                 */
#define BOARD_I2S_DIN              (GPIO_NUM_7)   /* I2S_DI, codec -> ESP32 */
#define BOARD_I2S_DOUT             (GPIO_NUM_5)   /* I2S_DO, ESP32 -> codec */
#define BOARD_AUDIO_PA_CTRL        (GPIO_NUM_1)   /* PA_CTRL, NS4150B enable */

/* ES8311 master clock ratio. 256*fs is the codec's default and what its
 * coefficient table is tuned for. */
#define BOARD_I2S_MCLK_MULTIPLE    (256)
