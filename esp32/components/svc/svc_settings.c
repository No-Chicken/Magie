#include "svc_settings.h"
#include "svc_time.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp_eebadge.h"
#include "bsp_audio.h"
#include "eebadge/storage.h"

static const char *TAG = "svc_settings";

#define SVC_NVS_NAMESPACE        "svc_settings"
#define SVC_NVS_KEY_BRIGHTNESS   "brightness"
#define SVC_NVS_KEY_VOLUME       "volume"

/* 下限 5 而非 0：0 会让屏幕全黑，用户无法再操作回来。与设置页滑块的
   lv_slider_set_range(slider, 5, 100) 一致。 */
#define SVC_BRIGHTNESS_MIN       (5)
#define SVC_BRIGHTNESS_MAX       (100)
#define SVC_BRIGHTNESS_DEFAULT   (100)

/* 下限 0（与亮度不同）：静音是合理的用户意图，而全黑屏会让用户没法操作回来。 */
#define SVC_VOLUME_MIN           (0)
#define SVC_VOLUME_MAX           (100)
#define SVC_VOLUME_DEFAULT       (50)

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
static bool s_persistence_available;
static bool s_nvs_open;
static eebadge_nvs_context_t s_nvs;
static eebadge_kv_store_t s_kv;

static int  s_brightness = SVC_BRIGHTNESS_DEFAULT;
static bool s_brightness_dirty;
static int  s_volume = SVC_VOLUME_DEFAULT;
static bool s_volume_dirty;

void svc_set_persistence_available(bool available)
{
    s_persistence_available = available;
}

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

static int clamp_volume(int percent)
{
    if (percent < SVC_VOLUME_MIN) {
        return SVC_VOLUME_MIN;
    }
    if (percent > SVC_VOLUME_MAX) {
        return SVC_VOLUME_MAX;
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

/* 防抖窗口到期：把停稳的值写进 flash。亮度和音量共用一个窗口和一次
   nvs_open —— 用户不会同时拖两个滑块，分开写只是多一次开销。 */
static void persist_cb(void *arg)
{
    (void)arg;

    if (!s_persistence_available || !s_nvs_open) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool bright_dirty = s_brightness_dirty;
    bool vol_dirty    = s_volume_dirty;
    int  bright_value = s_brightness;
    int  vol_value    = s_volume;
    xSemaphoreGive(s_lock);

    if (!bright_dirty && !vol_dirty) {
        return;
    }

    const bool bright_ok = !bright_dirty || s_kv.set(
        s_kv.ctx, SVC_NVS_KEY_BRIGHTNESS,
        &bright_value, sizeof(bright_value));
    const bool volume_ok = !vol_dirty || s_kv.set(
        s_kv.ctx, SVC_NVS_KEY_VOLUME,
        &vol_value, sizeof(vol_value));

    if (!bright_ok || !volume_ok || !s_kv.commit(s_kv.ctx)) {
        (void)s_kv.discard_pending(s_kv.ctx);
        /* dirty 保留 true，待下次用户改动时重新触发写入。不在此处自动重试：
           若 NVS 持续不可用，会变成无界重试循环。采用最佳努力持久化策略。 */
        ESP_LOGW(TAG, "persist failed, settings pending");
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 只在值没再变过时清 dirty：写盘期间用户可能又拖了滑块，
       那份新值还欠一次写入。 */
    if (bright_dirty && s_brightness == bright_value) {
        s_brightness_dirty = false;
        ESP_LOGI(TAG, "persisted brightness=%d", bright_value);
    }
    if (vol_dirty && s_volume == vol_value) {
        s_volume_dirty = false;
        ESP_LOGI(TAG, "persisted volume=%d", vol_value);
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "persist done, brightness=%d volume=%d", bright_value, vol_value);
}

esp_err_t svc_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    /* Runtime initialization is boot-owned; this service only opens its domain. */
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const esp_timer_create_args_t timer_args = {
        .callback        = persist_cb,
        .name            = "svc_persist",
        .dispatch_method = ESP_TIMER_TASK,
    };
    esp_err_t err = esp_timer_create(&timer_args, &s_persist_timer);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        ESP_LOGE(TAG, "timer create failed: %s", esp_err_to_name(err));
        return err;
    }

    /* 读回。键不存在是首次开机，不是错误。 */
    int32_t stored_bright = SVC_BRIGHTNESS_DEFAULT;
    int32_t stored_vol    = SVC_VOLUME_DEFAULT;
    if (s_persistence_available &&
        eebadge_nvs_open(&s_nvs, SVC_NVS_NAMESPACE)) {
        s_nvs_open = true;
        s_kv = eebadge_nvs_kv_store(&s_nvs);
        const eebadge_kv_probe_result_t bright_probe =
            s_kv.probe(s_kv.ctx, SVC_NVS_KEY_BRIGHTNESS);
        const eebadge_kv_probe_result_t volume_probe =
            s_kv.probe(s_kv.ctx, SVC_NVS_KEY_VOLUME);
        size_t bright_length = sizeof(stored_bright);
        size_t volume_length = sizeof(stored_vol);
        const bool bright_ok = bright_probe == EEBADGE_PROBE_ABSENT ||
            (bright_probe == EEBADGE_PROBE_PRESENT &&
             s_kv.get(s_kv.ctx, SVC_NVS_KEY_BRIGHTNESS,
                      &stored_bright, &bright_length) &&
             bright_length == sizeof(stored_bright));
        const bool volume_ok = volume_probe == EEBADGE_PROBE_ABSENT ||
            (volume_probe == EEBADGE_PROBE_PRESENT &&
             s_kv.get(s_kv.ctx, SVC_NVS_KEY_VOLUME,
                      &stored_vol, &volume_length) &&
             volume_length == sizeof(stored_vol));
        if (!bright_ok || !volume_ok) {
            ESP_LOGW(TAG, "settings read failed, using RAM defaults");
            stored_bright = SVC_BRIGHTNESS_DEFAULT;
            stored_vol = SVC_VOLUME_DEFAULT;
            eebadge_nvs_close(&s_nvs);
            s_nvs_open = false;
            s_persistence_available = false;
        }
    } else if (s_persistence_available) {
        ESP_LOGW(TAG, "settings namespace unavailable, using RAM defaults");
        s_persistence_available = false;
    } else {
        ESP_LOGW(TAG, "persistence unavailable, using RAM defaults");
    }

    s_brightness       = clamp_brightness((int)stored_bright);
    s_brightness_dirty = false;
    s_volume           = clamp_volume((int)stored_vol);
    s_volume_dirty     = false;
    s_ready            = true;

    /* 立刻应用，使开机就是用户上次的亮度，而不是先亮默认值再跳变。 */
    if (apply_brightness(s_brightness) != ESP_OK) {
        ESP_LOGW(TAG, "could not apply restored brightness");
    }
    ESP_LOGI(TAG, "ready, brightness=%d volume=%d", s_brightness, s_volume);
    if (svc_time_init() != ESP_OK) {
        ESP_LOGW(TAG, "time service unavailable, clock will not persist");
    }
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
    if (changed && s_persistence_available && s_nvs_open) {
        s_brightness_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed && s_persistence_available && s_nvs_open) {
        /* 每次变化都重置窗口：只有停稳的值才会落盘。
           定时器没在跑时 esp_timer_stop 返回 INVALID_STATE，无需处理。 */
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}

int svc_settings_volume_get(void)
{
    if (!s_ready) {
        return SVC_VOLUME_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_volume;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_volume_set(int percent)
{
    if (!s_ready) {
        /* 与亮度不同，这里直接返回错误：亮度那条降级路径的意义是「存储坏了
           也要能调背光」，而音量目前根本没有硬件出口，没有可降级的动作。 */
        ESP_LOGW(TAG, "svc not ready, volume ignored");
        return ESP_ERR_INVALID_STATE;
    }
    int value = clamp_volume(percent);

    const esp_err_t audio_error = bsp_audio_set_volume(value);
    if (audio_error != ESP_OK && audio_error != ESP_ERR_INVALID_STATE &&
        audio_error != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "codec volume not applied: %s",
                 esp_err_to_name(audio_error));
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (value != s_volume);
    s_volume = value;
    if (changed && s_persistence_available && s_nvs_open) {
        s_volume_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed && s_persistence_available && s_nvs_open) {
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}
