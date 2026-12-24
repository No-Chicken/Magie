/*
 * 显示、触摸与 LVGL adapter 的板级适配；引脚、尺寸和朝向来自板型配置。
 * CO5300 初始化序列、面板 gap 和触摸坐标变换必须匹配面板；刷新区域须按
 * 2 像素对齐，否则会出现显示偏移或刷新异常。
 */
#include "sdkconfig.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_sleep.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_co5300.h"
#if CONFIG_MAGIE_TOUCH_CST820
#include "esp_lcd_touch_cst816s.h"
#endif
#include "esp_lv_adapter.h"
#include "esp_lv_adapter_display.h"
#include "esp_lv_adapter_input.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "bsp_display.h"
#include "bsp_private.h"
#include "bsp_power.h"
#include "boards/board_select.h"
#if CONFIG_TINYRT_PERFORMANCE
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#endif

#define BSP_LCD_QSPI_FREQ_HZ    (80 * 1000 * 1000)
#include "bsp_display_direct.h"

/* PARTIAL 模式的条带高度。466 像素宽的 RGB565 采用对齐 stride；当前
   stride=960，32 行双缓冲共占 61,440 B 内部 SRAM。借用时读取实际 data_size。
   增大行数会提高连续内存需求，必须同时为协议栈和业务任务保留内部 SRAM。 */
#define BSP_LCD_DRAW_BUF_ROWS   (32)

/* QSPI 的数据线数量，用于估算 TE 的传输窗口。 */
#define BSP_LCD_QSPI_DATA_LINES (4)

#if BSP_LCD_TEAR_TE_SYNC && !CONFIG_SPIRAM
#error "TE sync needs a full-screen buffer (466*466*2); enable PSRAM or clear BSP_LCD_TEAR_TE_SYNC"
#endif

static const char *TAG = "bsp_display";

static esp_lcd_panel_handle_t  s_panel_handle = NULL;
static esp_lcd_panel_io_handle_t s_io_handle = NULL;
lv_display_t *bsp_display_handle;
static uint8_t                 s_brightness = 0;
#if CONFIG_TINYRT_PERFORMANCE && !BSP_LCD_TEAR_TE_SYNC
/* FIFO order matches QSPI color-completion interrupts. Count one completed
 * LVGL refresh only at its last chunk; this is bus telemetry, not optical FPS. */
typedef struct { uint32_t bytes; bool last; int64_t refresh_started; } transfer_probe_t;
static transfer_probe_t s_transfer_probe[32];
static uint32_t s_probe_head,s_probe_tail,s_probe_chunks,s_probe_refreshes,s_probe_errors;
static uint64_t s_probe_bytes;
static int64_t s_probe_refresh_started,s_probe_last_done;
static uint64_t s_probe_refresh_us,s_probe_strip_idle_us;
static uint32_t s_probe_refresh_max_us,s_probe_strip_idle_max_us;
static portMUX_TYPE s_probe_mux=portMUX_INITIALIZER_UNLOCKED;
static bool IRAM_ATTR probe_color_done(esp_lcd_panel_io_handle_t io,
                                     esp_lcd_panel_io_event_data_t *event,void *ctx)
{
    (void)io;(void)event;
    portENTER_CRITICAL_ISR(&s_probe_mux);
    if(s_probe_tail!=s_probe_head){
        const transfer_probe_t *p=&s_transfer_probe[s_probe_tail++%32];
        s_probe_last_done=esp_timer_get_time();
        s_probe_chunks++;s_probe_bytes+=p->bytes;
        if(p->last) {
            s_probe_refreshes++;
            uint32_t elapsed=(uint32_t)(s_probe_last_done-p->refresh_started);
            s_probe_refresh_us+=elapsed;
            if(elapsed>s_probe_refresh_max_us)s_probe_refresh_max_us=elapsed;
        }
    } else s_probe_errors++;
    portEXIT_CRITICAL_ISR(&s_probe_mux);
    return esp_lv_adapter_display_notify_color_trans_done_from_isr((lv_display_t *)ctx);
}
static esp_err_t probe_draw(lv_display_t *disp,esp_lcd_panel_handle_t panel,
                           int x1,int y1,int x2,int y2,const void *pixels,void *ctx)
{
    (void)ctx;
    portENTER_CRITICAL(&s_probe_mux);
    if(s_probe_head-s_probe_tail>=32){
        s_probe_errors++;portEXIT_CRITICAL(&s_probe_mux);return ESP_ERR_NO_MEM;
    }
    int64_t submitted=esp_timer_get_time();
    if(!s_probe_refresh_started)s_probe_refresh_started=submitted;
    else if(s_probe_head==s_probe_tail && s_probe_last_done) {
        /* 同一轮刷新内总线已空却还未提交下一条带，单独计量绘制供给间隙。
         * 不包含两轮刷新之间的正常空闲，也不当作光学撕裂测量。 */
        uint32_t idle=(uint32_t)(submitted-s_probe_last_done);
        s_probe_strip_idle_us+=idle;
        if(idle>s_probe_strip_idle_max_us)s_probe_strip_idle_max_us=idle;
    }
    bool last=bsp_display_direct_mode?bsp_display_direct_last:lv_display_flush_is_last(disp);
    s_transfer_probe[s_probe_head++%32]=(transfer_probe_t){
        (uint32_t)(x2-x1)*(uint32_t)(y2-y1)*2,last,s_probe_refresh_started};
    if(last)s_probe_refresh_started=0;
    portEXIT_CRITICAL(&s_probe_mux);
    esp_err_t result=esp_lcd_panel_draw_bitmap(panel,x1,y1,x2,y2,pixels);
    if(result!=ESP_OK){
        /* Failed submission has no completion; only this LVGL producer writes head. */
        portENTER_CRITICAL(&s_probe_mux);s_probe_head--;s_probe_errors++;s_probe_refresh_started=0;portEXIT_CRITICAL(&s_probe_mux);
    }
    return result;
}
static void probe_report(void *unused)
{
    (void)unused;int64_t previous=esp_timer_get_time();
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(10000));
        int64_t current=esp_timer_get_time();
        portENTER_CRITICAL(&s_probe_mux);
        uint32_t chunks=s_probe_chunks,refreshes=s_probe_refreshes,errors=s_probe_errors;
        uint64_t bytes=s_probe_bytes;
        uint64_t refresh_us=s_probe_refresh_us,idle_us=s_probe_strip_idle_us;
        uint32_t refresh_max=s_probe_refresh_max_us,idle_max=s_probe_strip_idle_max_us;
        s_probe_chunks=s_probe_refreshes=s_probe_errors=0;s_probe_bytes=0;
        s_probe_refresh_us=s_probe_strip_idle_us=0;s_probe_refresh_max_us=s_probe_strip_idle_max_us=0;
        portEXIT_CRITICAL(&s_probe_mux);
        ESP_LOGI("PANEL_PERF","window_us=%" PRId64 " completed_refreshes=%lu chunks=%lu bytes=%" PRIu64 " errors=%lu",
                 current-previous,(unsigned long)refreshes,(unsigned long)chunks,bytes,(unsigned long)errors);
        ESP_LOGI("PANEL_PERF","refresh_total_us=%" PRIu64 " refresh_max_us=%lu strip_idle_total_us=%" PRIu64 " strip_idle_max_us=%lu",
                 refresh_us,(unsigned long)refresh_max,idle_us,(unsigned long)idle_max);
        previous=current;
    }
}
#endif
#if CONFIG_MAGIE_HAS_TOUCH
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
    {0x51, (uint8_t[]){0x00}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

static esp_err_t panel_command(uint8_t command, const void *data, size_t size)
{
    return esp_lcd_panel_io_tx_param(s_io_handle, 0x02 << 24 | command << 8, data, size);
}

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
    return panel_command(0x51, &s_brightness, 1);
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

/* CO5300 刷新区域须向外扩展到 2 像素边界；PARTIAL 刷新也使用此回调。 */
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
    /* TE 整帧传输使用 PSRAM 直接 DMA；整帧 bounce buffer 会超出内部 SRAM 预算。
       PARTIAL 模式使用内部 SRAM 缓冲，避免 DMA、渲染和 XIP 同时争用 MSPI 带宽；
       PSRAM DMA 欠载会导致传输失败和条带错位。 */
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

#if CONFIG_MAGIE_HAS_TOUCH
/* ---- 触摸（挂在共用 I2C 上的电容控制器） ---- */
static esp_err_t bsp_touch_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_LCD_TOUCH_RST,
        /* INT 引脚启用中断通知模式；GPIO_NUM_NC 选择轮询。
           控制器读取由适配器处理，ISR 仅通知触摸事件。 */
#if CONFIG_MAGIE_TOUCH_POLLING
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

#if CONFIG_MAGIE_TOUCH_CST820
    /* CST820 的寄存器与 CST816 系列兼容。 */
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG();
#else
#error "MAGIE_HAS_TOUCH is set but no touch controller flag is selected"
#endif
    tp_io_config.scl_speed_hz = BOARD_I2C_CLK_SPEED_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bsp_priv_i2c_bus(), &tp_io_config, &tp_io_handle),
                        TAG, "touch panel io failed");

    return esp_lcd_touch_new_i2c_cst816s(tp_io_handle, &tp_cfg, &s_tp_handle);
}
#endif /* CONFIG_MAGIE_HAS_TOUCH */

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
        /* 半透明底色保证性能监视文字在照片壁纸上可读。 */
        lv_obj_set_style_bg_opa(disp->perf_label, LV_OPA_70, 0);
        lv_obj_set_style_bg_color(disp->perf_label, lv_color_black(), 0);
        lv_obj_set_style_text_color(disp->perf_label, lv_color_white(), 0);
        lv_obj_set_style_pad_all(disp->perf_label, 4, 0);
        lv_obj_set_style_radius(disp->perf_label, 6, 0);
    }
    esp_lv_adapter_unlock();
}
#endif /* CONFIG_LV_USE_PERF_MONITOR */

static bool s_touch_wakeup_ready;

static void IRAM_ATTR touch_wakeup_isr(void *arg)
{
    (void)arg;
    /* GPIO wake 与运行 IRQ 共用电平类型；首次通知后屏蔽，释放后重装。 */
    (void)gpio_intr_disable(BOARD_LCD_TOUCH_INT);
    bsp_power_touch_wake_from_isr();
}

static esp_err_t touch_wakeup_init(void)
{
    /* 活动时继续轮询坐标；此中断专门保留休眠期间的首次触摸。 */
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << BOARD_LCD_TOUCH_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&config);
    if (err == ESP_OK) err = bsp_priv_gpio_isr_init();
    if (err == ESP_OK) err = gpio_isr_handler_add(BOARD_LCD_TOUCH_INT, touch_wakeup_isr, NULL);
    bool handler_added = err == ESP_OK;
    if (err == ESP_OK) err = gpio_wakeup_enable(BOARD_LCD_TOUCH_INT, GPIO_INTR_LOW_LEVEL);
    if (err == ESP_OK) err = esp_sleep_enable_gpio_wakeup();
    if (err != ESP_OK) {
        (void)gpio_intr_disable(BOARD_LCD_TOUCH_INT);
        (void)gpio_wakeup_disable(BOARD_LCD_TOUCH_INT);
        if (handler_added) (void)gpio_isr_handler_remove(BOARD_LCD_TOUCH_INT);
    }
    return err;
}

void bsp_priv_touch_wakeup_set(bool enabled)
{
    if (!s_touch_wakeup_ready) return;
    (void)gpio_intr_disable(BOARD_LCD_TOUCH_INT);
    esp_err_t err = enabled ? gpio_wakeup_enable(BOARD_LCD_TOUCH_INT, GPIO_INTR_LOW_LEVEL)
                            : gpio_wakeup_disable(BOARD_LCD_TOUCH_INT);
    if (err != ESP_OK) ESP_LOGW(TAG, "touch wake=%d failed: %s", enabled, esp_err_to_name(err));
}

void bsp_priv_touch_wakeup_rearm(void)
{
    if (!s_touch_wakeup_ready || bsp_power_screen_off() || gpio_get_level(BOARD_LCD_TOUCH_INT) == 0) return;
    esp_err_t err = gpio_intr_enable(BOARD_LCD_TOUCH_INT);
    if (err != ESP_OK) {
        s_touch_wakeup_ready = false;
        ESP_LOGW(TAG, "touch wake rearm failed, keeping polling: %s", esp_err_to_name(err));
    }
}

static bool s_panel_asleep;

/* 面板自身休眠会停掉扫描和像素供电，显存和亮度保留。DCS 规定进入和退出后都要等 120 ms。
   只在适配器任务里、没有刷屏时调用。唤醒命令没发出去时，下次退出空闲再试。 */
static void panel_sleep_set(bool sleep)
{
    if (sleep == s_panel_asleep) return;
    esp_err_t err = sleep ? panel_command(LCD_CMD_DISPOFF, NULL, 0) : ESP_OK;
    if (err == ESP_OK) err = panel_command(sleep ? LCD_CMD_SLPIN : LCD_CMD_SLPOUT, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    if (err == ESP_OK && !sleep) err = panel_command(LCD_CMD_DISPON, NULL, 0);
    if (err != ESP_OK) ESP_LOGW(TAG, "panel sleep=%d failed: %s", sleep, esp_err_to_name(err));
    s_panel_asleep = sleep || err != ESP_OK;
}

static esp_err_t display_idle_enter(void *arg)
{
    (void)arg;
    if (!s_touch_wakeup_ready || !bsp_power_sleep_ready()) return ESP_ERR_INVALID_STATE;
    if (bsp_power_screen_off()) panel_sleep_set(true);
    return ESP_OK;
}

static esp_err_t display_idle_exit(void *arg)
{
    (void)arg;
    bsp_power_sleep_ready_set(false);
    panel_sleep_set(false);
    return ESP_OK;
}

/* ---- 对外 API ---- */
lv_display_t *bsp_display_start(void)
{
    esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    /* 将 tick 唤醒从每秒 1000 次降为 100 次；输入仍保持原轮询周期。 */
    adapter_cfg.tick_period_ms = 10;
    adapter_cfg.auto_sleep.enable = true;
    adapter_cfg.auto_sleep.mode = ESP_LV_ADAPTER_AUTO_SLEEP_MODE_PAUSE;
    adapter_cfg.auto_sleep.idle_timeout_ms = 1000;
    adapter_cfg.auto_sleep.callbacks.on_enter_sleep = display_idle_enter;
    adapter_cfg.auto_sleep.callbacks.on_exit_sleep = display_idle_exit;
#if CONFIG_FREERTOS_NUMBER_OF_CORES > 1
    adapter_cfg.task_core_id = 0;
#endif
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
            /* 内部 SRAM 双缓冲可直接用于 DMA，减少 bounce copy，并避免绘图写入
               与 PSRAM 图源读取、XIP 取指争用 MSPI 带宽。 */
            .buffer_height = BSP_LCD_DRAW_BUF_ROWS,
            .use_psram = false,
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
#if CONFIG_TINYRT_PERFORMANCE && !BSP_LCD_TEAR_TE_SYNC
    if(esp_lv_adapter_set_default_display_idf_callback_registration_enabled(false)!=ESP_OK)return NULL;
#endif
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "register display failed");
        return NULL;
    }
    bsp_display_handle=disp;
    lv_display_add_event_cb(disp, rounder_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
#if CONFIG_TINYRT_PERFORMANCE && !BSP_LCD_TEAR_TE_SYNC
    const esp_lcd_panel_io_callbacks_t probe_callbacks={.on_color_trans_done=probe_color_done};
    const esp_lv_adapter_draw_bitmap_callbacks_t probe_draw_callbacks={.custom_draw_bitmap=probe_draw};
    if(esp_lcd_panel_io_register_event_callbacks(s_io_handle,&probe_callbacks,disp)!=ESP_OK ||
       esp_lv_adapter_set_draw_bitmap_callbacks(disp,&probe_draw_callbacks,NULL)!=ESP_OK)return NULL;
    /* The reporter only snapshots the IRQ counters and logs them from task context. */
    if(xTaskCreateWithCaps(probe_report,"panel_perf",3072,NULL,2,NULL,
                           MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS &&
       xTaskCreate(probe_report,"panel_perf",3072,NULL,2,NULL)!=pdPASS)return NULL;
#endif

    /* 直接渲染为面板所需的大端 RGB565，避免 flush 阶段整缓冲字节交换。 */
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);

#if CONFIG_MAGIE_HAS_TOUCH
    if (bsp_touch_init() != ESP_OK) {
        ESP_LOGE(TAG, "touch init failed");
        return NULL;
    }
    const esp_lv_adapter_touch_config_t touch_cfg = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_tp_handle);
    s_indev = esp_lv_adapter_register_touch(&touch_cfg);
    if (!s_indev) return NULL;
    esp_err_t wake_err = touch_wakeup_init();
    s_touch_wakeup_ready = wake_err == ESP_OK;
    if (wake_err != ESP_OK)
        ESP_LOGW(TAG, "touch wake unavailable, polling remains active: %s", esp_err_to_name(wake_err));
#endif

    bsp_display_brightness_set(0);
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
