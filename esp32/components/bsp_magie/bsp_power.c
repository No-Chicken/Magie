#include "bsp_power.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "esp_private/esp_clk.h"
#include "sdkconfig.h"

static const char *TAG = "bsp_power";
static esp_pm_lock_handle_t s_performance_lock;
static bool s_low_power;

static esp_err_t configure_mode(bool low)
{
    const esp_pm_config_t config = {
        .max_freq_mhz = low ? 80 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = 80,
        .light_sleep_enable = false,
    };
    return esp_pm_configure(&config);
}

esp_err_t bsp_power_management_init(void)
{
    if (s_performance_lock) return ESP_OK;
    /* 首版保持输入和外设时钟可用。Light-sleep 待触摸唤醒板上验收后单独引入。 */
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
    if (err != ESP_OK) {
        /* acquire 失败时不 release；configure 失败时保持活动性能直到删除。 */
        if (acquired) (void)esp_pm_lock_release(s_performance_lock);
        (void)esp_pm_lock_delete(s_performance_lock);
        s_performance_lock = NULL;
        return err;
    }
    ESP_LOGI(TAG, "DFS ready: active=%d MHz, locked=80 MHz, light sleep disabled",
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    return ESP_OK;
}

esp_err_t bsp_power_low_power_set(bool enabled)
{
    if (!s_performance_lock) return ESP_ERR_INVALID_STATE;
    if (enabled == s_low_power) return ESP_OK;
    /* 解锁先恢复 CPU，再恢复显示任务节奏；所有调用由 UI 生命周期串行执行。 */
    /* FreeRTOS 活动任务本身也持 CPU_MAX 锁，因此锁屏必须同时限制最高频率。 */
    esp_err_t err = configure_mode(enabled);
    if (err != ESP_OK) return err;
    err = enabled ? esp_pm_lock_release(s_performance_lock)
                  : esp_pm_lock_acquire(s_performance_lock);
    if (err != ESP_OK) {
        (void)configure_mode(s_low_power);
        return err;
    }
    s_low_power = enabled;
    ESP_LOGI(TAG, "low=%d cpu=%d MHz", enabled, esp_clk_cpu_freq() / 1000000);
    return ESP_OK;
}
