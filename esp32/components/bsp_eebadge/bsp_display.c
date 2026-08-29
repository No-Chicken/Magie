/*
 * 显示：CO5300 AMOLED 走 QSPI、挂在共用 I2C 上的电容触摸控制器，以及把它们注册给 LVGL
 * adapter。引脚和尺寸来自选中的板型配置（boards/<board>/board.h）；这个文件只知道能力
 * 开关。
 *
 * CO5300 的初始化命令序列、面板 gap（0x06）、刷新区域取整回调（面板要求 2 像素对齐）和
 * 触摸镜像标志，都是从最初的板级调试里原样搬过来的；不要去「优化」这些值，否则屏幕显示
 * 会不对。
 */
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_check.h"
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
#if CONFIG_LV_USE_PERF_MONITOR
/* 为了 disp->perf_label；见 bsp_display_place_perf_monitor()。 */
#include "display/lv_display_private.h"
#endif

#include "bsp_display.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#define BSP_LCD_QSPI_FREQ_HZ    (80 * 1000 * 1000)
#define BSP_LCD_TEAR_TE_SYNC    (0)

/* QSPI 的数据线数量，用于估算 TE 的传输窗口。 */
#define BSP_LCD_QSPI_DATA_LINES (4)

#if BSP_LCD_TEAR_TE_SYNC && !CONFIG_SPIRAM
#error "TE sync needs a full-screen buffer (466*466*2); enable PSRAM or clear BSP_LCD_TEAR_TE_SYNC"
#endif

static const char *TAG = "bsp_display";

static esp_lcd_panel_handle_t  s_panel_handle = NULL;
static esp_lcd_panel_io_handle_t s_io_handle = NULL;
static uint8_t                 s_brightness = 0;
#if CONFIG_EEBADGE_HAS_TOUCH
static esp_lcd_touch_handle_t  s_tp_handle = NULL;
static lv_indev_t             *s_indev = NULL;
#endif

/* 这块 466x466 AMOLED 面板的 CO5300 厂商初始化序列。 */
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

/* ---- 亮度（CO5300 命令 0x51） ---- */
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

/* CO5300 要求刷新区域对齐到 2 像素边界。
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

/* ---- 面板（CO5300 走 QSPI） ---- */
static esp_err_t bsp_panel_init(void)
{
    const int max_transfer_sz = BOARD_LCD_H_RES * BOARD_LCD_V_RES * BOARD_LCD_BITS_PER_PIXEL / 8;

    ESP_LOGI(TAG, "Init QSPI bus");
    const spi_bus_config_t buscfg = CO5300_PANEL_BUS_QSPI_CONFIG(
        BOARD_LCD_PCLK, BOARD_LCD_DATA0, BOARD_LCD_DATA1, BOARD_LCD_DATA2, BOARD_LCD_DATA3,
        max_transfer_sz);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BOARD_LCD_SPI_NUM, &buscfg, SPI_DMA_CH_AUTO),
                        TAG, "spi_bus_initialize failed");

    esp_lcd_panel_io_spi_config_t io_config = CO5300_PANEL_IO_QSPI_CONFIG(BOARD_LCD_CS, NULL, NULL);
    io_config.trans_queue_depth = BOARD_LCD_TRANS_QUEUE_DEPTH;
    io_config.pclk_hz = BSP_LCD_QSPI_FREQ_HZ;
#if BSP_LCD_TEAR_TE_SYNC
    /* 让 DMA 直接从 PSRAM 里读绘图缓冲。只有 TE/FULL 模式需要这个：不开的话 SPI 驱动会把
       PSRAM 缓冲当成不能 DMA 的，于是每次 flush 都要 memcpy 到一块同样大小的 *内部* SRAM
       临时缓冲里，而一整帧 466x466x16bpp 是 424 KB —— 比整个内部 DRAM 池都大 —— 所以它会
       以 ESP_ERR_NO_MEM 失败，什么都到不了面板。

       在 PARTIAL 模式下故意不开。直接 PSRAM DMA 和 MSPI 总线上其他所有东西共享带宽，而在
       打开了 SPIRAM_FETCH_INSTRUCTIONS / SPIRAM_RODATA / XIP_FROM_PSRAM 的情况下，这个
       应用的代码和 rodata 也住在那儿。PARTIAL 模式下 LVGL 还会在 DMA 读当前那块的同时，
       往另一块 PSRAM 缓冲里渲染下一条 stripe，两股流量加起来会把 DMA 饿死：
       「DMA TX underflow detected」，传输返回 ESP_ERR_INVALID_STATE，面板上出现错位的
       条带。TE 模式能蒙过去，是因为传输进行时 CPU 大部分时间都停在等 TE 脉冲上。 */
    io_config.flags.psram_dma_direct = 1;
#endif
    ESP_LOGI(TAG, "QSPI pclk %d MHz", BSP_LCD_QSPI_FREQ_HZ / 1000000);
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

    esp_lcd_panel_set_gap(s_panel_handle, 0x06, 0);
    esp_lcd_panel_reset(s_panel_handle);
    esp_lcd_panel_init(s_panel_handle);
    esp_lcd_panel_disp_on_off(s_panel_handle, true);
    return ESP_OK;
}

#if CONFIG_EEBADGE_HAS_TOUCH
/* ---- 触摸（挂在共用 I2C 上的电容控制器） ---- */
static esp_err_t bsp_touch_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_LCD_TOUCH_RST,
        /* 只要给了 INT 引脚，LVGL adapter 就会切到 IRQ 模式，之后只在 ISR 里读控制器。
           传 GPIO_NUM_NC 会让它继续走 I2C 轮询。 */
#if CONFIG_EEBADGE_TOUCH_POLLING
        .int_gpio_num = GPIO_NUM_NC,
#else
        .int_gpio_num = BOARD_LCD_TOUCH_INT,
#endif
        .levels = { .reset = 0, .interrupt = 0 },
        /* 朝向是按板子来的；见对应板型的 board.h。 */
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
    /* CST820 的寄存器与 CST816 系列兼容。 */
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
#else
#error "EEBADGE_HAS_TOUCH is set but no touch controller flag is selected"
#endif
    tp_io_config.scl_speed_hz = BOARD_I2C_CLK_SPEED_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bsp_priv_i2c_bus(), &tp_io_config, &tp_io_handle),
                        TAG, "touch panel io failed");

#if CONFIG_EEBADGE_TOUCH_CST9217
    return esp_lcd_touch_new_i2c_cst9217(tp_io_handle, &tp_cfg, &s_tp_handle);
#else
    return esp_lcd_touch_new_i2c_cst816s(tp_io_handle, &tp_cfg, &s_tp_handle);
#endif
}
#endif /* CONFIG_EEBADGE_HAS_TOUCH */

/* ---- LVGL 性能监视卡的摆放 ---- */
#if CONFIG_LV_USE_PERF_MONITOR

#define BSP_PERF_CARD_INSET_PX  (54)

static void bsp_display_place_perf_monitor(lv_display_t *disp)
{
    if (!disp) {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        ESP_LOGW(TAG, "perf monitor placement skipped: LVGL lock failed");
        return;
    }
    if (disp->perf_label) {
        lv_obj_align(disp->perf_label, LV_ALIGN_BOTTOM_MID, 0, -BSP_PERF_CARD_INSET_PX);
        /* 原生那张卡是透明底加透明字，压在照片壁纸上根本看不清。它是个诊断浮层，所以给它
           加个背景。 */
        lv_obj_set_style_bg_opa(disp->perf_label, LV_OPA_70, 0);
        lv_obj_set_style_bg_color(disp->perf_label, lv_color_black(), 0);
        lv_obj_set_style_text_color(disp->perf_label, lv_color_white(), 0);
        lv_obj_set_style_pad_all(disp->perf_label, 4, 0);
        lv_obj_set_style_radius(disp->perf_label, 6, 0);
    }
    esp_lv_adapter_unlock();
}
#endif /* CONFIG_LV_USE_PERF_MONITOR */

/* ---- 对外 API ---- */
lv_display_t *bsp_display_start(void)
{
    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        ESP_LOGE(TAG, "lv adapter init failed");
        return NULL;
    }

    if (bsp_panel_init() != ESP_OK) {
        return NULL;
    }

    /* 共用总线（触摸、PMIC、RTC、IMU、EEPROM、codec）。即使是不带触摸的编译配置也要把它
       拉起来，这样自检和各传感器才能用。 */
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
#if BSP_LCD_TEAR_TE_SYNC
            /* TE 同步总是整帧渲染，所以 buffer_height 被忽略，一块全屏缓冲就够
               （466*466*2 = 424 KB，在 PSRAM 里）。上面那个 #error 已经保证了这里有
               PSRAM。 */
            .buffer_height = BOARD_LCD_V_RES,
            .use_psram = true,
            .require_double_buffer = false,
#elif CONFIG_SPIRAM
            .buffer_height = 64,
            .use_psram = true,
            .require_double_buffer = true,
#else
            /* 没有 PSRAM（比如换成不带 PSRAM 的芯片）：在内部 SRAM 里开一块小的单缓冲，
               让板子至少还能开机、还能画。 */
            .buffer_height = 16,
            .use_psram = false,
            .require_double_buffer = false,
#endif
            .enable_ppa_accel = false,
        },
#if BSP_LCD_TEAR_TE_SYNC
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TE_SYNC,
        .te_sync = {
            .gpio_num = BOARD_LCD_TE,
            /* 0 = 让适配器用默认值（Tvdl 13ms / Tvdh 1ms @60Hz），下面三个参数
               是它换算传输窗口用的。 */
            .time_tvdl_ms = 0,
            .time_tvdh_ms = 0,
            .bus_freq_hz = BSP_LCD_QSPI_FREQ_HZ,
            .data_lines = BSP_LCD_QSPI_DATA_LINES,
            .bits_per_pixel = BOARD_LCD_BITS_PER_PIXEL,
            .intr_type = GPIO_INTR_DISABLE,   /* 自动判边沿 */
            .refresh_window_percent = 0,      /* 默认 66% */
        },
#else
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
        .te_sync = ESP_LV_ADAPTER_TE_SYNC_DISABLED(),
#endif
    };
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "register display failed");
        return NULL;
    }
    lv_display_add_event_cb(disp, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    /* 让 LVGL 直接按面板要的大端 RGB565 渲染，省掉每帧一次全缓冲字节交换*/
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);

#if CONFIG_EEBADGE_HAS_TOUCH
    if (bsp_touch_init() != ESP_OK) {
        ESP_LOGE(TAG, "touch init failed");
        return NULL;
    }
    const esp_lv_adapter_touch_config_t touch_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_tp_handle);
    s_indev = esp_lv_adapter_register_touch(&touch_cfg);
#endif

    bsp_display_brightness_set(100);
    esp_lv_adapter_start();

#if CONFIG_LV_USE_PERF_MONITOR
    /* 放在 esp_lv_adapter_start() 之后：那张卡是 lv_display_create() 建的，所以此时它已经
       存在了，而这个调用自己会取 LVGL 锁。 */
    bsp_display_place_perf_monitor(disp);
#endif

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
