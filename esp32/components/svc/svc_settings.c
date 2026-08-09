#include "svc_settings.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bsp_eebadge.h"

static const char *TAG = "svc_settings";

#define SVC_NVS_NAMESPACE        "eebadge"
#define SVC_NVS_KEY_BRIGHTNESS   "brightness"

/* 下限 5 而非 0：0 会让屏幕全黑，用户无法再操作回来。与设置页滑块的
   lv_slider_set_range(slider, 5, 100) 一致。 */
#define SVC_BRIGHTNESS_MIN       (5)
#define SVC_BRIGHTNESS_MAX       (100)
#define SVC_BRIGHTNESS_DEFAULT   (100)

/* 拖动滑块会连续触发几十次 VALUE_CHANGED，而 NVS 分区只有 24 KB
   (partitions_16mb.csv)。每次停手写一次，而不是每个事件写一次。 */
#define SVC_PERSIST_DEBOUNCE_US  (500 * 1000)

/* 写面板的超时。给足但不无限等：这条路径可能在 LVGL 任务里跑，
   卡住会连带卡住界面。 */
#define SVC_PANEL_LOCK_TIMEOUT_MS (1000)

/* 缓存由 s_lock 保护：set() 在 LVGL 任务里跑，防抖回调在 esp_timer 任务里
   跑，两者访问同一份数据。不赌 int32 访问的原子性。 */
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_persist_timer;
static bool s_ready;

static int  s_brightness = SVC_BRIGHTNESS_DEFAULT;
static bool s_brightness_dirty;

static int clamp_brightness(int percent)
{
    if (percent < SVC_BRIGHTNESS_MIN) {
        return SVC_BRIGHTNESS_MIN;
    }
    if (percent > SVC_BRIGHTNESS_MAX) {
        return SVC_BRIGHTNESS_MAX;
    }
    return percent;
}

/*
 * 面板与 LVGL 的刷新共用同一条 QSPI 总线，而本函数可能来自 LVGL 任务
 * （滑块回调，已持锁）也可能来自别的任务（svc_init 在 app_main 里）。
 * esp_lvgl_adapter 的锁是递归的（xSemaphoreCreateRecursiveMutex），
 * 所以两种情况下取锁都安全。
 */
static esp_err_t apply_brightness(int percent)
{
    esp_err_t err = bsp_display_lock(SVC_PANEL_LOCK_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "display lock timeout, brightness not applied");
        return err;
    }
    err = bsp_display_brightness_set(percent);
    bsp_display_unlock();
    return err;
}

/* 防抖窗口到期：把停稳的值写进 flash。 */
static void persist_cb(void *arg)
{
    (void)arg;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool dirty = s_brightness_dirty;
    int  value = s_brightness;
    xSemaphoreGive(s_lock);

    if (!dirty) {
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_i32(handle, SVC_NVS_KEY_BRIGHTNESS, value);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if (err != ESP_OK) {
        /* dirty 保留 true，待下次用户改变亮度时重新触发写入。不在此处自动重试：
           若 NVS 持续不可用，会变成无界重试循环。采用最佳努力持久化策略。 */
        ESP_LOGW(TAG, "persist failed: %s, brightness pending", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "persisted brightness=%d", value);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 只在值没再变过时清 dirty：写盘期间用户可能又拖了滑块，
       那份新值还欠一次写入。 */
    if (s_brightness == value) {
        s_brightness_dirty = false;
    }
    xSemaphoreGive(s_lock);
}

esp_err_t svc_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    /* NVS 由本模块负责初始化：工程里没有别处做这件事。 */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs unusable (%s), reformatting", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const esp_timer_create_args_t timer_args = {
        .callback        = persist_cb,
        .name            = "svc_persist",
        .dispatch_method = ESP_TIMER_TASK,
    };
    err = esp_timer_create(&timer_args, &s_persist_timer);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        ESP_LOGE(TAG, "timer create failed: %s", esp_err_to_name(err));
        return err;
    }

    /* 读回。键不存在是首次开机，不是错误。 */
    int32_t stored = SVC_BRIGHTNESS_DEFAULT;
    nvs_handle_t handle;
    if (nvs_open(SVC_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        int32_t value = 0;
        if (nvs_get_i32(handle, SVC_NVS_KEY_BRIGHTNESS, &value) == ESP_OK) {
            stored = value;
        } else {
            ESP_LOGI(TAG, "no stored brightness, using default %d",
                     SVC_BRIGHTNESS_DEFAULT);
        }
        nvs_close(handle);
    } else {
        ESP_LOGW(TAG, "nvs namespace unavailable, using default %d",
                 SVC_BRIGHTNESS_DEFAULT);
    }

    s_brightness       = clamp_brightness((int)stored);
    s_brightness_dirty = false;
    s_ready            = true;

    /* 立刻应用，使开机就是用户上次的亮度，而不是先亮默认值再跳变。 */
    if (apply_brightness(s_brightness) != ESP_OK) {
        ESP_LOGW(TAG, "could not apply restored brightness");
    }
    ESP_LOGI(TAG, "ready, brightness=%d", s_brightness);
    return ESP_OK;
}

int svc_settings_brightness_get(void)
{
    if (!s_ready) {
        return SVC_BRIGHTNESS_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_brightness;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_brightness_set(int percent)
{
    if (!s_ready) {
        /* svc 未就绪时（NVS/mutex/timer 初始化失败）仍然把值压到面板：
           存储故障不该把一个显示功能整体关掉，面板背光和持久化存储是
           两件正交的事。这条路径不碰 s_lock / s_persist_timer —— 两者
           此时可能是 NULL，取用会崩。因此缓存、dirty 标记、持久化定时器
           都不动，直接把结果返回给调用方。 */
        int degraded_value = clamp_brightness(percent);
        ESP_LOGW(TAG, "svc not ready, brightness applied but will not be remembered");
        return apply_brightness(degraded_value);
    }
    int value = clamp_brightness(percent);

    /* 先写硬件：缓存必须反映面板的真实状态，所以失败时不更新缓存。 */
    esp_err_t err = apply_brightness(value);
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (value != s_brightness);
    s_brightness = value;
    if (changed) {
        s_brightness_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed) {
        /* 每次变化都重置窗口：只有停稳的值才会落盘。
           定时器没在跑时 esp_timer_stop 返回 INVALID_STATE，无需处理。 */
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}
