#include "bsp_power.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "esp_private/esp_clk.h"
#include "sdkconfig.h"
#include "esp_attr.h"
#include "esp_lv_adapter.h"
#include "bsp_button.h"
#include "bsp_private.h"
#include "boards/board_select.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "bsp_power";
static esp_pm_lock_handle_t s_performance_lock;
static atomic_bool s_low_power;
static atomic_bool s_sleep_ready;
static atomic_bool s_screen_off;
static atomic_bool s_touch_pending;
static _Atomic(TaskHandle_t) s_wake_task;
static esp_pm_lock_handle_t s_usb_awake_lock;
static bool s_usb_awake_held;

static void power_wake_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* 客户版关闭控制台，IDF 自带 USB 防休眠选项受控制台配置约束。
           在这里独立保护数据连接。 */
        bool connected = usb_serial_jtag_is_connected();
        if (connected != s_usb_awake_held) {
            esp_err_t err = connected ? esp_pm_lock_acquire(s_usb_awake_lock)
                                      : esp_pm_lock_release(s_usb_awake_lock);
            if (err == ESP_OK) s_usb_awake_held = connected;
            else ESP_LOGW(TAG, "USB sleep lock update failed: %s", esp_err_to_name(err));
        }
        if (connected) bsp_power_wake();
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(connected ? 100 : 1000)))
            bsp_power_wake();
    }
}

static esp_err_t configure_mode(bool low)
{
    const esp_pm_config_t config = {
        .max_freq_mhz = low ? 80 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = 80,
#if CONFIG_FREERTOS_USE_TICKLESS_IDLE
        .light_sleep_enable = low,
#else
        .light_sleep_enable = false,
#endif
    };
    return esp_pm_configure(&config);
}

esp_err_t bsp_power_management_init(void)
{
    if (s_performance_lock) return ESP_OK;
    /* 活动模式保持性能；锁屏由适配器和输入共同控制自动 Light-sleep。 */
    const esp_pm_config_t config = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = 80,
        .light_sleep_enable = false,
    };
    esp_err_t err = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ui_active", &s_performance_lock);
    if (err != ESP_OK) return err;
    err = esp_pm_lock_acquire(s_performance_lock);
    bool acquired = err == ESP_OK;
    if (acquired) err = esp_pm_configure(&config);
    if (err == ESP_OK)
        err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_data", &s_usb_awake_lock);
    if (err == ESP_OK) {
        TaskHandle_t task = NULL;
        if (xTaskCreate(power_wake_task, "power_wake", 2048, NULL, 6, &task) != pdPASS)
            err = ESP_ERR_NO_MEM;
        else atomic_store(&s_wake_task, task);
    }
    if (err != ESP_OK) {
        /* acquire 失败时不 release；configure 失败时保持活动性能直到删除。 */
        if (s_usb_awake_lock) {
            (void)esp_pm_lock_delete(s_usb_awake_lock);
            s_usb_awake_lock = NULL;
        }
        if (acquired) (void)esp_pm_lock_release(s_performance_lock);
        (void)esp_pm_lock_delete(s_performance_lock);
        s_performance_lock = NULL;
        return err;
    }
    ESP_LOGI(TAG, "DFS ready: active=%d MHz, locked=80 MHz",
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    return ESP_OK;
}

esp_err_t bsp_power_low_power_set(bool enabled)
{
    if (!s_performance_lock) return ESP_ERR_INVALID_STATE;
    if (enabled == atomic_load(&s_low_power)) return ESP_OK;
    bsp_power_wake();
    /* 解锁先恢复 CPU，再恢复显示任务节奏；所有调用由 UI 生命周期串行执行。 */
    /* FreeRTOS 活动任务本身也持 CPU_MAX 锁，因此锁屏必须同时限制最高频率。 */
    esp_err_t err = configure_mode(enabled);
    if (err != ESP_OK) return err;
    err = enabled ? esp_pm_lock_release(s_performance_lock)
                  : esp_pm_lock_acquire(s_performance_lock);
    if (err != ESP_OK) {
        (void)configure_mode(atomic_load(&s_low_power));
        return err;
    }
    atomic_store(&s_low_power, enabled);
    ESP_LOGI(TAG, "low=%d cpu=%d MHz", enabled, esp_clk_cpu_freq() / 1000000);
    return ESP_OK;
}

void bsp_power_wake(void)
{
    atomic_store(&s_sleep_ready, false);
    (void)esp_lv_adapter_request_wake();
}

void IRAM_ATTR bsp_power_wake_from_isr(void)
{
    atomic_store(&s_sleep_ready, false);
    /* GPIO ISR 服务在 cache 关闭时仍可运行；适配器调用交给普通任务。 */
    TaskHandle_t task = atomic_load(&s_wake_task);
    if (task) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(task, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

void IRAM_ATTR bsp_power_touch_wake_from_isr(void)
{
    atomic_store(&s_touch_pending, true);
    bsp_power_wake_from_isr();
}

bool bsp_power_touch_wake_take(void)
{
    bool pending = atomic_exchange(&s_touch_pending, false);
    bsp_priv_touch_wakeup_rearm();
    return pending;
}

void bsp_power_screen_off_set(bool off)
{
    if (atomic_exchange(&s_screen_off, off) == off) return;
    bsp_priv_touch_wakeup_set(!off);
    if (off) atomic_store(&s_touch_pending, false);
}

bool bsp_power_screen_off(void) { return atomic_load(&s_screen_off); }

void bsp_power_sleep_ready_set(bool ready)
{
    if (ready) atomic_store(&s_sleep_ready, true);
    else bsp_power_wake();
}

bool bsp_power_sleep_ready(void)
{
#if !CONFIG_FREERTOS_USE_TICKLESS_IDLE || CONFIG_PM_POWER_DOWN_PERIPHERAL_IN_LIGHT_SLEEP
    return false;
#else
    if (!atomic_load(&s_low_power) || !atomic_load(&s_sleep_ready) ||
        atomic_load(&s_touch_pending) || !bsp_button_sleep_ready() ||
        usb_serial_jtag_is_connected()) return false;
    /* 模式快照之外再读引脚，覆盖边沿刚发生、任务尚未采到的窗口。 */
    return (atomic_load(&s_screen_off) || gpio_get_level(BOARD_LCD_TOUCH_INT) != 0) &&
           gpio_get_level(BOARD_BUTTON_GPIO) != BOARD_BUTTON_ACTIVE_LEVEL &&
           gpio_get_level(BOARD_BUTTON_POWER_GPIO) != BOARD_BUTTON_POWER_ACTIVE_LEVEL;
#endif
}
