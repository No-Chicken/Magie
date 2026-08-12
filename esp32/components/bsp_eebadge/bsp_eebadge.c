/*
 * BSP for EEBadge. Pins/geometry come from the selected board profile
 * (boards/<board>/board.h); this file only knows capability flags.
 *
 * The CO5300 init command sequence, the panel gap (0x06), the invalidate-area
 * rounder (2-pixel alignment required by the panel) and each profile's touch
 * orientation are reproduced exactly from board bring-up; do not "optimize"
 * these values or the panel/touch mapping will not work correctly.
 */
#include "sdkconfig.h"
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
#if CONFIG_EEBADGE_TOUCH_CST9217
#include "esp_lcd_touch_cst9217.h"
#endif
#if CONFIG_EEBADGE_TOUCH_CST820
#include "esp_lcd_touch_cst816s.h"
#endif
#include "esp_lv_adapter.h"
#include "esp_lv_adapter_display.h"
#include "esp_lv_adapter_input.h"

#include "bsp_display_mask.h"
#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

static const char *TAG = "bsp_eebadge";
static bsp_display_rgb565_pre_submit_cb_t
    s_rgb565_pre_submit_callback;
static void *s_rgb565_pre_submit_user_ctx;

static esp_lcd_panel_handle_t  s_panel_handle = NULL;
static esp_lcd_panel_io_handle_t s_io_handle = NULL;
static uint8_t                 s_brightness = 0;
/* The I2C bus is shared by touch, PMIC, RTC, IMU, EEPROM and the codec, so it
   is NOT gated on the touch capability. */
static i2c_master_bus_handle_t s_i2c_handle = NULL;
#if CONFIG_EEBADGE_HAS_TOUCH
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

#if CONFIG_EEBADGE_TE_DIAGNOSTICS
static portMUX_TYPE s_te_diagnostics_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_te_diagnostics_edges;
static int64_t s_te_diagnostics_last_report_us;
static esp_timer_handle_t s_te_diagnostics_timer;

static void IRAM_ATTR te_diagnostics_isr(void *arg)
{
    (void)arg;
    portENTER_CRITICAL_ISR(&s_te_diagnostics_lock);
    ++s_te_diagnostics_edges;
    portEXIT_CRITICAL_ISR(&s_te_diagnostics_lock);
}

static void te_diagnostics_report(void *arg)
{
    (void)arg;
    const int64_t now_us = esp_timer_get_time();
    const int64_t elapsed_signed =
        now_us - s_te_diagnostics_last_report_us;
    s_te_diagnostics_last_report_us = now_us;
    if (elapsed_signed <= 0) {
        return;
    }

    portENTER_CRITICAL(&s_te_diagnostics_lock);
    const uint32_t edges = s_te_diagnostics_edges;
    s_te_diagnostics_edges = 0;
    portEXIT_CRITICAL(&s_te_diagnostics_lock);

    const uint64_t window_us = (uint64_t)elapsed_signed;
    const uint64_t hz_milli =
        ((uint64_t)edges * 1000000000ULL) / window_us;
    ESP_LOGI(
        TAG,
        "EEBADGE_TE edges=%" PRIu32 " window_us=%" PRIu64
        " hz_milli=%" PRIu64,
        edges, window_us, hz_milli);
}

static esp_err_t te_diagnostics_start(void)
{
    const gpio_config_t te_gpio_config = {
        .pin_bit_mask = 1ULL << BOARD_LCD_TE,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    ESP_RETURN_ON_ERROR(
        gpio_config(&te_gpio_config),
        TAG, "TE diagnostic GPIO config failed");

    esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_LOWMED);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_RETURN_ON_ERROR(
            err, TAG, "TE diagnostic ISR service install failed");
    }
    ESP_RETURN_ON_ERROR(
        gpio_isr_handler_add(
            BOARD_LCD_TE, te_diagnostics_isr, NULL),
        TAG, "TE diagnostic ISR handler add failed");

    const esp_timer_create_args_t timer_args = {
        .callback = te_diagnostics_report,
        .name = "lcd_te_diag",
    };
    err = esp_timer_create(&timer_args, &s_te_diagnostics_timer);
    if (err != ESP_OK) {
        gpio_isr_handler_remove(BOARD_LCD_TE);
        ESP_RETURN_ON_ERROR(
            err, TAG, "TE diagnostic timer create failed");
    }

    s_te_diagnostics_last_report_us = esp_timer_get_time();
    err = esp_timer_start_periodic(s_te_diagnostics_timer, 1000000);
    if (err != ESP_OK) {
        esp_timer_delete(s_te_diagnostics_timer);
        s_te_diagnostics_timer = NULL;
        gpio_isr_handler_remove(BOARD_LCD_TE);
        ESP_RETURN_ON_ERROR(
            err, TAG, "TE diagnostic timer start failed");
    }

    ESP_LOGI(
        TAG,
        "EEBADGE_TE_DIAGNOSTICS gpio=%d edge=rising window_us=1000000",
        (int)BOARD_LCD_TE);
    return ESP_OK;
}
#endif

#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS
typedef struct {
    int64_t frame_started_us;
    int64_t render_started_us;
    int64_t flush_started_us;
    int64_t wait_started_us;
    uint64_t render_us;
    uint64_t submit_us;
    uint64_t mask_us;
    uint64_t driver_us;
    uint64_t wait_us;
    uint64_t max_wait_us;
    uint64_t pixels;
    uint32_t flush_count;
    uint32_t flush_seq;
    uint32_t stall_reported_seq;
    int16_t x1;
    int16_t y1;
    int16_t x2;
    int16_t y2;
    bool wait_active;
} bsp_display_diagnostics_t;

static portMUX_TYPE s_display_diagnostics_lock =
    portMUX_INITIALIZER_UNLOCKED;
static bsp_display_diagnostics_t s_display_diagnostics;
static esp_timer_handle_t s_display_diagnostics_timer;
static uint32_t s_framebuffer_diagnostic_count;

static uint64_t diagnostics_elapsed_us(
    int64_t now_us, int64_t started_us)
{
    return now_us >= started_us ?
           (uint64_t)(now_us - started_us) : 0U;
}

static void display_diagnostics_event_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    const int64_t now_us = esp_timer_get_time();

    switch (code) {
    case LV_EVENT_REFR_START:
        s_display_diagnostics.frame_started_us = now_us;
        s_display_diagnostics.render_us = 0U;
        s_display_diagnostics.submit_us = 0U;
        s_display_diagnostics.mask_us = 0U;
        s_display_diagnostics.driver_us = 0U;
        s_display_diagnostics.wait_us = 0U;
        s_display_diagnostics.max_wait_us = 0U;
        s_display_diagnostics.pixels = 0U;
        s_display_diagnostics.flush_count = 0U;
        break;
    case LV_EVENT_RENDER_START:
        s_display_diagnostics.render_started_us = now_us;
        break;
    case LV_EVENT_RENDER_READY:
        s_display_diagnostics.render_us += diagnostics_elapsed_us(
            now_us, s_display_diagnostics.render_started_us);
        break;
    case LV_EVENT_FLUSH_START: {
        const lv_area_t *area =
            (const lv_area_t *)lv_event_get_param(e);
        s_display_diagnostics.flush_started_us = now_us;
        ++s_display_diagnostics.flush_count;
        if (area != NULL) {
            s_display_diagnostics.pixels +=
                (uint64_t)lv_area_get_width(area) *
                (uint64_t)lv_area_get_height(area);
            portENTER_CRITICAL(&s_display_diagnostics_lock);
            ++s_display_diagnostics.flush_seq;
            s_display_diagnostics.x1 = (int16_t)area->x1;
            s_display_diagnostics.y1 = (int16_t)area->y1;
            s_display_diagnostics.x2 = (int16_t)area->x2;
            s_display_diagnostics.y2 = (int16_t)area->y2;
            portEXIT_CRITICAL(&s_display_diagnostics_lock);
        }
        break;
    }
    case LV_EVENT_FLUSH_FINISH:
        s_display_diagnostics.submit_us += diagnostics_elapsed_us(
            now_us, s_display_diagnostics.flush_started_us);
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        portENTER_CRITICAL(&s_display_diagnostics_lock);
        s_display_diagnostics.wait_started_us = now_us;
        s_display_diagnostics.wait_active = true;
        portEXIT_CRITICAL(&s_display_diagnostics_lock);
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH: {
        int64_t started_us;
        portENTER_CRITICAL(&s_display_diagnostics_lock);
        started_us = s_display_diagnostics.wait_started_us;
        s_display_diagnostics.wait_active = false;
        portEXIT_CRITICAL(&s_display_diagnostics_lock);
        const uint64_t elapsed_us =
            diagnostics_elapsed_us(now_us, started_us);
        s_display_diagnostics.wait_us += elapsed_us;
        if (elapsed_us > s_display_diagnostics.max_wait_us) {
            s_display_diagnostics.max_wait_us = elapsed_us;
        }
        break;
    }
    case LV_EVENT_REFR_READY: {
        const uint64_t total_us = diagnostics_elapsed_us(
            now_us, s_display_diagnostics.frame_started_us);
        if (total_us > BSP_RENDER_SLOW_US) {
            ESP_LOGI(
                TAG,
                "EEBADGE_FRAME total_us=%" PRIu64
                " render_us=%" PRIu64
                " submit_us=%" PRIu64
                " mask_us=%" PRIu64
                " driver_us=%" PRIu64
                " wait_us=%" PRIu64
                " max_wait_us=%" PRIu64
                " pixels=%" PRIu64 " flushes=%" PRIu32,
                total_us,
                s_display_diagnostics.render_us,
                s_display_diagnostics.submit_us,
                s_display_diagnostics.mask_us,
                s_display_diagnostics.driver_us,
                s_display_diagnostics.wait_us,
                s_display_diagnostics.max_wait_us,
                s_display_diagnostics.pixels,
                s_display_diagnostics.flush_count);
        }
        break;
    }
    default:
        break;
    }
}

static void display_diagnostics_watchdog(void *arg)
{
    (void)arg;
    const int64_t now_us = esp_timer_get_time();
    int64_t wait_started_us;
    uint32_t seq;
    int16_t x1;
    int16_t y1;
    int16_t x2;
    int16_t y2;
    bool report = false;

    portENTER_CRITICAL(&s_display_diagnostics_lock);
    wait_started_us = s_display_diagnostics.wait_started_us;
    seq = s_display_diagnostics.flush_seq;
    x1 = s_display_diagnostics.x1;
    y1 = s_display_diagnostics.y1;
    x2 = s_display_diagnostics.x2;
    y2 = s_display_diagnostics.y2;
    if (s_display_diagnostics.wait_active &&
            seq != s_display_diagnostics.stall_reported_seq &&
            diagnostics_elapsed_us(now_us, wait_started_us) >= 250000U) {
        s_display_diagnostics.stall_reported_seq = seq;
        report = true;
    }
    portEXIT_CRITICAL(&s_display_diagnostics_lock);

    if (report) {
        ESP_LOGE(
            TAG,
            "EEBADGE_FLUSH_STALL seq=%" PRIu32
            " wait_us=%" PRIu64 " area=%d,%d-%d,%d",
            seq, diagnostics_elapsed_us(now_us, wait_started_us),
            (int)x1, (int)y1, (int)x2, (int)y2);
    }
}

static esp_err_t display_diagnostics_start(lv_display_t *disp)
{
    lv_display_add_event_cb(
        disp, display_diagnostics_event_cb, LV_EVENT_ALL, NULL);
    const esp_timer_create_args_t timer_args = {
        .callback = display_diagnostics_watchdog,
        .name = "lcd_flush_diag",
    };
    ESP_RETURN_ON_ERROR(
        esp_timer_create(
            &timer_args, &s_display_diagnostics_timer),
        TAG, "display diagnostic timer create failed");
    ESP_RETURN_ON_ERROR(
        esp_timer_start_periodic(s_display_diagnostics_timer, 250000),
        TAG, "display diagnostic timer start failed");
    ESP_LOGI(
        TAG,
        "EEBADGE_DISPLAY_DIAGNOSTICS slow_us=%u stall_us=250000",
        (unsigned)BSP_RENDER_SLOW_US);
    return ESP_OK;
}
#endif

static esp_err_t display_draw_bitmap(
    lv_display_t *disp,
    esp_lcd_panel_handle_t panel,
    int x_start, int y_start, int x_end, int y_end,
    const void *color_map, void *user_ctx)
{
    (void)disp;
    (void)user_ctx;
#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS
    int64_t started_us = esp_timer_get_time();
#endif
    if (s_rgb565_pre_submit_callback != NULL) {
        s_rgb565_pre_submit_callback(
            (uint16_t *)color_map,
            x_start, y_start, x_end, y_end,
            s_rgb565_pre_submit_user_ctx);
    }
    (void)bsp_display_mask_outside_disc_rgb565(
        (uint16_t *)color_map,
        x_start, y_start, x_end, y_end,
        BOARD_LCD_H_RES, BOARD_LCD_V_RES);
#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS
    s_display_diagnostics.mask_us += diagnostics_elapsed_us(
        esp_timer_get_time(), started_us);
    if (x_start == 0 && y_start == 0 &&
            x_end == BOARD_LCD_H_RES &&
            y_end == BOARD_LCD_V_RES &&
            s_framebuffer_diagnostic_count < 16U) {
        const bsp_display_rgb565_fingerprint_t fingerprint =
            bsp_display_fingerprint_rgb565(
                (const uint16_t *)color_map,
                (size_t)BOARD_LCD_H_RES * BOARD_LCD_V_RES);
        ESP_LOGI(
            TAG,
            "EEBADGE_FRAMEBUFFER seq=%" PRIu32
            " nonzero=%u fnv1a=%08" PRIx32,
            s_framebuffer_diagnostic_count++,
            (unsigned)fingerprint.nonzero_pixels,
            fingerprint.fnv1a);
    }
    started_us = esp_timer_get_time();
#endif
    const esp_err_t err = esp_lcd_panel_draw_bitmap(
        panel, x_start, y_start, x_end, y_end, color_map);
#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS
    s_display_diagnostics.driver_us += diagnostics_elapsed_us(
        esp_timer_get_time(), started_us);
#endif
    return err;
}

esp_err_t bsp_display_set_rgb565_pre_submit_callback(
    bsp_display_rgb565_pre_submit_cb_t callback,
    void *user_ctx)
{
    s_rgb565_pre_submit_callback = callback;
    s_rgb565_pre_submit_user_ctx =
        callback != NULL ? user_ctx : NULL;
    return ESP_OK;
}

_Static_assert(BOARD_LCD_BUFFER_HEIGHT == BOARD_LCD_V_RES,
               "EEBadge requires a full-height LVGL draw buffer");
_Static_assert(BOARD_LCD_BUFFER_COUNT == 2,
               "EEBadge requires exactly two LVGL draw buffers");
_Static_assert(BOARD_LCD_SPI_TRANSFER_ROWS > 0 &&
                   BOARD_LCD_SPI_TRANSFER_ROWS <= BOARD_LCD_V_RES,
               "SPI transfers must fit within the panel height");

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

/* ---- I2C ---- */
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

bool bsp_priv_display_ready(void)
{
    return s_panel_handle != NULL && s_io_handle != NULL;
}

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

/* CO5300 requires refresh areas aligned to a 2-pixel boundary.
   注意：只有 PARTIAL 模式会走到这里（FULL 模式下 LVGL 在派发
   LV_EVENT_INVALIDATE_AREA 之前就直接整屏重绘了）。有 PSRAM 的板子现在是
   FULL 模式，所以这个回调实际只在无 PSRAM 的降级路径上生效——不是死代码，
   别删。466 本身是偶数，整屏刷出天然满足对齐要求。 */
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
    io_config.pclk_hz = BOARD_LCD_QSPI_FREQ_HZ;
    ESP_LOGI(TAG, "QSPI pclk %u MHz",
             (unsigned)(BOARD_LCD_QSPI_FREQ_HZ / 1000000));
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
/* ---- Touch (capacitive controller on the shared I2C bus) ---- */
static esp_err_t bsp_touch_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_LCD_TOUCH_RST,
        /* The LVGL adapter switches to IRQ mode as soon as an INT GPIO is
           present, and then reads the controller only from the ISR. Passing
           GPIO_NUM_NC keeps it polling over I2C instead. */
#if CONFIG_EEBADGE_TOUCH_POLLING
        .int_gpio_num = GPIO_NUM_NC,
#else
        .int_gpio_num = BOARD_LCD_TOUCH_INT,
#endif
        .levels = { .reset = 0, .interrupt = 0 },
        /* Orientation is board-specific; see the profile's board.h. */
        .flags = {
            .swap_xy  = BOARD_LCD_TOUCH_SWAP_XY,
            .mirror_x = BOARD_LCD_TOUCH_MIRROR_X,
            .mirror_y = BOARD_LCD_TOUCH_MIRROR_Y,
        },
    };
    esp_lcd_panel_io_handle_t tp_io_handle = NULL;

#if CONFIG_EEBADGE_TOUCH_CST9217
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
#elif CONFIG_EEBADGE_TOUCH_CST820
    /* CST820 is register-compatible with the CST816 family. */
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
#else
#error "EEBADGE_HAS_TOUCH is set but no touch controller flag is selected"
#endif
    tp_io_config.scl_speed_hz = BOARD_I2C_CLK_SPEED_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_handle, &tp_io_config, &tp_io_handle),
                        TAG, "touch panel io failed");

#if CONFIG_EEBADGE_TOUCH_CST9217
    return esp_lcd_touch_new_i2c_cst9217(tp_io_handle, &tp_cfg, &s_tp_handle);
#else
    return esp_lcd_touch_new_i2c_cst816s(tp_io_handle, &tp_cfg, &s_tp_handle);
#endif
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

    /* Shared bus (touch, PMIC, RTC, IMU, EEPROM, codec). Brought up even on a
       touchless build so the self-test and the sensors can use it. */
    if (bsp_priv_i2c_init() != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus init failed");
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
        /* 渲染模式不能直接设，适配器从 tear_avoid_mode 推导
           （display_manager_pick_render_mode）：DOUBLE_FULL / TRIPLE_FULL /
           TE_SYNC -> RENDER_MODE_FULL，NONE -> RENDER_MODE_PARTIAL。

           这里只能填 NONE 或 TE_SYNC：display_manager_validate() 对
           PANEL_IF_OTHER（QSPI 走的就是这条）只放行这两个，DOUBLE_FULL 之类
           是 RGB / MIPI-DSI 专属，填了会直接注册失败（实测日志：
           "tear mode 1 unsupported on panel interface 2"），不是警告降级，
           而是 register_display 返回 NULL —— 板子会看门狗挂死。

           TE_SYNC 也能拿到 FULL 模式（背景模糊需要它：LVGL 的模糊就地读当前
           绘制缓冲并裁剪到 clip_area，PARTIAL 的 466x50 条带会在每条边界采样
           到被截断的邻域而出现接缝），而且只要一个全屏缓冲。但它依赖 GPIO9 的
           TE 走线真的接到屏上——board.h 里那行至今标着 unused yet，没人验证过，
           TE 无脉冲会让刷新阻塞。所以先留 NONE 把板子跑起来。
           那么现在是 PARTIAL：ui_page_home_panel_set_blur() 里的运行时判断会
           自动不开模糊，面板显示为纯半透明黑。 */
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "register display failed");
        return NULL;
    }
    const esp_lv_adapter_draw_bitmap_callbacks_t draw_callbacks = {
        .custom_draw_bitmap = display_draw_bitmap,
    };
    if (esp_lv_adapter_set_draw_bitmap_callbacks(
            disp, &draw_callbacks, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "display draw callback registration failed");
        return NULL;
    }
    lv_display_add_event_cb(disp, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_add_event_cb(
        disp, refresh_start_event_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(
        disp, refresh_ready_event_cb, LV_EVENT_REFR_READY, NULL);
#if CONFIG_EEBADGE_DISPLAY_DIAGNOSTICS
    if (display_diagnostics_start(disp) != ESP_OK) {
        ESP_LOGE(TAG, "display diagnostics failed to start");
        return NULL;
    }
#endif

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
#if CONFIG_EEBADGE_TE_DIAGNOSTICS
    if (te_diagnostics_start() != ESP_OK) {
        ESP_LOGE(TAG, "TE diagnostics failed to start");
        return NULL;
    }
#endif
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
