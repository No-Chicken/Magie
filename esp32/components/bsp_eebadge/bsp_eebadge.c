/*
 * BSP for EEBadge (Waveshare ESP32-S3-Touch-AMOLED-1.75 hardware).
 *
 * The CO5300 init command sequence, the panel gap (0x06), the invalidate-area
 * rounder (2-pixel alignment required by the panel) and the touch mirror flags
 * are reproduced exactly from the original board bring-up; do not "optimize"
 * these values or the panel will not display correctly.
 */
#include <inttypes.h>
#include <limits.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_lv_adapter.h"
#include "esp_lv_adapter_display.h"
#include "esp_lv_adapter_input.h"

#include "bsp_eebadge.h"
#include "boards/board_select.h"

static const char *TAG = "bsp_eebadge";

static esp_lcd_panel_handle_t  s_panel_handle = NULL;
static esp_lcd_panel_io_handle_t s_io_handle = NULL;
static uint8_t                 s_brightness = 0;
#if CONFIG_EEBADGE_HAS_TOUCH
static i2c_master_bus_handle_t s_i2c_handle = NULL;
static esp_lcd_touch_handle_t  s_tp_handle = NULL;
static lv_indev_t             *s_indev = NULL;
#endif

#define BSP_RENDER_LOG_INTERVAL 120U
#define BSP_RENDER_SLOW_US 32000U

typedef struct {
    int64_t started_us;
    uint64_t total_us;
    uint64_t max_us;
    uint32_t count;
    uint32_t over_32ms;
    bool active;
    bool first_reported;
} bsp_render_stats_t;

static bsp_render_stats_t s_render_stats;

_Static_assert(BOARD_LCD_BUFFER_HEIGHT == BOARD_LCD_V_RES,
               "EEBadge requires a full-height LVGL draw buffer");
_Static_assert(BOARD_LCD_BUFFER_COUNT == 2,
               "EEBadge requires exactly two LVGL draw buffers");
_Static_assert(BOARD_LCD_SPI_TRANSFER_ROWS > 0 &&
                   BOARD_LCD_SPI_TRANSFER_ROWS < BOARD_LCD_V_RES,
               "SPI transfers must be bounded below the full panel height");

/* CO5300 vendor init sequence for this 466x466 AMOLED panel. */
static const co5300_lcd_init_cmd_t s_lcd_init_cmds[] = {
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x35, (uint8_t[]){0x00}, 1, 0},
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0xFF}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

#if CONFIG_EEBADGE_HAS_TOUCH
/* ---- I2C ---- */
static esp_err_t bsp_i2c_init(void)
{
    if (s_i2c_handle) {
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .i2c_port   = BOARD_I2C_NUM,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_handle);
}
#endif /* CONFIG_EEBADGE_HAS_TOUCH */

/* ---- Brightness (CO5300 command 0x51) ---- */
esp_err_t bsp_display_brightness_set(int brightness_percent)
{
    if (s_panel_handle == NULL || s_io_handle == NULL) {
        ESP_LOGE(TAG, "panel not initialized");
        return ESP_ERR_INVALID_STATE;
    }
    if (brightness_percent < 0 || brightness_percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    s_brightness = (uint8_t)(brightness_percent * 255 / 100);
    uint32_t lcd_cmd = 0x51;
    lcd_cmd &= 0xff;
    lcd_cmd <<= 8;
    lcd_cmd |= 0x02 << 24;
    return esp_lcd_panel_io_tx_param(s_io_handle, lcd_cmd, &s_brightness, 1);
}

int bsp_display_brightness_get(void)
{
    if (s_panel_handle == NULL) {
        return -1;
    }
    return s_brightness * 100 / 255;
}

esp_err_t bsp_display_rotation_set(bsp_display_rotation_t rotation)
{
    if (s_panel_handle == NULL || s_io_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t madctl;
    switch (rotation) {
    case BSP_DISPLAY_ROTATE_0:   madctl = 0x00; break;
    case BSP_DISPLAY_ROTATE_90:  madctl = 0x60; break;
    case BSP_DISPLAY_ROTATE_180: madctl = 0xC0; break;
    case BSP_DISPLAY_ROTATE_270: madctl = 0xA0; break;
    default: return ESP_ERR_INVALID_ARG;
    }
    uint32_t lcd_cmd = 0x36;
    lcd_cmd &= 0xff;
    lcd_cmd <<= 8;
    lcd_cmd |= 0x02 << 24;
    return esp_lcd_panel_io_tx_param(s_io_handle, lcd_cmd, &madctl, 1);
}

/* CO5300 requires refresh areas aligned to a 2-pixel boundary. */
static void rounder_event_cb(lv_event_t *e)
{
    lv_area_t *area = (lv_area_t *)lv_event_get_param(e);
    area->x1 = (area->x1 >> 1) << 1;
    area->y1 = (area->y1 >> 1) << 1;
    area->x2 = ((area->x2 >> 1) << 1) + 1;
    area->y2 = ((area->y2 >> 1) << 1) + 1;
}

static void refresh_start_event_cb(lv_event_t *e)
{
    (void)e;
    s_render_stats.started_us = esp_timer_get_time();
    s_render_stats.active = true;
}

static void refresh_ready_event_cb(lv_event_t *e)
{
    (void)e;
    if (!s_render_stats.active) {
        return;
    }

    const int64_t elapsed_signed =
        esp_timer_get_time() - s_render_stats.started_us;
    s_render_stats.active = false;
    if (elapsed_signed < 0) {
        return;
    }

    const uint64_t elapsed_us = (uint64_t)elapsed_signed;
    if (!s_render_stats.first_reported) {
        ESP_LOGI(TAG, "EEBADGE_RENDER_FIRST duration_us=%" PRIu64,
                 elapsed_us);
        s_render_stats.first_reported = true;
    }
    if (UINT64_MAX - s_render_stats.total_us < elapsed_us) {
        s_render_stats.total_us = UINT64_MAX;
    } else {
        s_render_stats.total_us += elapsed_us;
    }
    if (elapsed_us > s_render_stats.max_us) {
        s_render_stats.max_us = elapsed_us;
    }
    if (elapsed_us > BSP_RENDER_SLOW_US) {
        ++s_render_stats.over_32ms;
    }

    ++s_render_stats.count;
    if (s_render_stats.count < BSP_RENDER_LOG_INTERVAL) {
        return;
    }

    ESP_LOGI(TAG,
             "EEBADGE_RENDER count=%u total_us=%" PRIu64
             " avg_us=%" PRIu64 " max_us=%" PRIu64 " over_32ms=%u",
             (unsigned)s_render_stats.count,
             s_render_stats.total_us,
             s_render_stats.total_us / s_render_stats.count,
             s_render_stats.max_us,
             (unsigned)s_render_stats.over_32ms);
    s_render_stats.total_us = 0;
    s_render_stats.max_us = 0;
    s_render_stats.count = 0;
    s_render_stats.over_32ms = 0;
}

/* ---- Panel (CO5300 over QSPI) ---- */
static esp_err_t bsp_panel_init(void)
{
    const int max_transfer_sz =
        BOARD_LCD_H_RES * BOARD_LCD_SPI_TRANSFER_ROWS *
        BOARD_LCD_BITS_PER_PIXEL / 8;

    ESP_LOGI(TAG, "Init QSPI bus");
    const spi_bus_config_t buscfg = CO5300_PANEL_BUS_QSPI_CONFIG(
        BOARD_LCD_PCLK, BOARD_LCD_DATA0, BOARD_LCD_DATA1, BOARD_LCD_DATA2, BOARD_LCD_DATA3,
        max_transfer_sz);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BOARD_LCD_SPI_NUM, &buscfg, SPI_DMA_CH_AUTO),
                        TAG, "spi_bus_initialize failed");

    esp_lcd_panel_io_spi_config_t io_config = CO5300_PANEL_IO_QSPI_CONFIG(BOARD_LCD_CS, NULL, NULL);
    io_config.trans_queue_depth = BOARD_LCD_TRANS_QUEUE_DEPTH;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_LCD_SPI_NUM,
                        &io_config, &s_io_handle), TAG, "new_panel_io_spi failed");

    co5300_vendor_config_t vendor_config = {
        .init_cmds = s_lcd_init_cmds,
        .init_cmds_size = sizeof(s_lcd_init_cmds) / sizeof(s_lcd_init_cmds[0]),
        .flags = { .use_qspi_interface = 1 },
    };
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = BOARD_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = BOARD_LCD_BITS_PER_PIXEL,
        .vendor_config = &vendor_config,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_co5300(s_io_handle, &panel_config, &s_panel_handle),
                        TAG, "new_panel_co5300 failed");

    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_set_gap(s_panel_handle, 0x06, 0),
        TAG, "panel gap failed");
    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_reset(s_panel_handle), TAG, "panel reset failed");
    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_init(s_panel_handle), TAG, "panel init failed");
    ESP_RETURN_ON_ERROR(
        esp_lcd_panel_disp_on_off(s_panel_handle, true),
        TAG, "panel display-on failed");
    return ESP_OK;
}

#if CONFIG_EEBADGE_HAS_TOUCH
/* ---- Touch (CST9217 on I2C) ---- */
static esp_err_t bsp_touch_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "i2c init failed");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_LCD_TOUCH_RST,
        .int_gpio_num = BOARD_LCD_TOUCH_INT,
        .levels = { .reset = 0, .interrupt = 0 },
        .flags = { .swap_xy = 0, .mirror_x = 1, .mirror_y = 1 },
    };
    esp_lcd_panel_io_handle_t tp_io_handle = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    tp_io_config.scl_speed_hz = BOARD_I2C_CLK_SPEED_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_handle, &tp_io_config, &tp_io_handle),
                        TAG, "touch panel io failed");
    return esp_lcd_touch_new_i2c_cst9217(tp_io_handle, &tp_cfg, &s_tp_handle);
}
#endif /* CONFIG_EEBADGE_HAS_TOUCH */

/* ---- Public API ---- */
lv_display_t *bsp_display_start(void)
{
    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_cfg.task_stack_size = BOARD_LVGL_TASK_STACK_BYTES;
    adapter_cfg.stack_in_psram = false;
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        ESP_LOGE(TAG, "lv adapter init failed");
        return NULL;
    }

    if (bsp_panel_init() != ESP_OK) {
        return NULL;
    }

    esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel_handle,
        .panel_io = s_io_handle,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BOARD_LCD_H_RES,
            .ver_res = BOARD_LCD_V_RES,
            .buffer_height = BOARD_LCD_BUFFER_HEIGHT,
            .use_psram = true,
            .require_double_buffer = true,
            .enable_ppa_accel = false,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "register display failed");
        return NULL;
    }
    lv_display_add_event_cb(disp, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_add_event_cb(
        disp, refresh_start_event_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(
        disp, refresh_ready_event_cb, LV_EVENT_REFR_READY, NULL);

#if CONFIG_EEBADGE_HAS_TOUCH
    if (bsp_touch_init() != ESP_OK) {
        ESP_LOGE(TAG, "touch init failed");
        return NULL;
    }
    const esp_lv_adapter_touch_config_t touch_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_tp_handle);
    s_indev = esp_lv_adapter_register_touch(&touch_cfg);
#endif

    if (bsp_display_brightness_set(100) != ESP_OK) {
        return NULL;
    }
    if (esp_lv_adapter_start() != ESP_OK) {
        ESP_LOGE(TAG, "lv adapter start failed");
        return NULL;
    }
    ESP_LOGI(
        TAG,
        "EEBADGE_DISPLAY buffer_height=%u buffers=%u refresh_ms=%u spi_rows=%u queue_depth=%u psram_free=%u",
        (unsigned)BOARD_LCD_BUFFER_HEIGHT,
        (unsigned)BOARD_LCD_BUFFER_COUNT,
        (unsigned)LV_DEF_REFR_PERIOD,
        (unsigned)BOARD_LCD_SPI_TRANSFER_ROWS,
        (unsigned)BOARD_LCD_TRANS_QUEUE_DEPTH,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return disp;
}

esp_err_t bsp_display_lock(uint32_t timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms);
}

void bsp_display_unlock(void)
{
    esp_lv_adapter_unlock();
}
