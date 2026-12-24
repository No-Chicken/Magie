#include "svc_settings.h"
#include "svc_settings_internal.h"
#include "svc_ota.h"
#include "svc_time.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bsp_audio.h"
#include "bsp_display.h"
#include <string.h>

static const char *TAG = "svc_settings";

#define SVC_NVS_NAMESPACE        "magie"
#define SVC_NVS_KEY_BRIGHTNESS   "brightness"
#define SVC_NVS_KEY_VOLUME       "volume"
#define SVC_NVS_KEY_LANGUAGE     "language"
#define SVC_NVS_KEY_ACTIONS      "interactions"
#define SVC_NVS_KEY_CHARGE_SCREEN "charge_screen"
#define SVC_NVS_KEY_SCREEN_OFF    "screen_off"
#define SVC_NVS_KEY_LOCK_TIMEOUT  "lock_timeout"
#define SVC_NVS_KEY_WALLPAPER     "wallpaper_idx"
#define SVC_ACTIONS_DEFAULT      0x020100

/* 下限 5 而非 0：0 会让屏幕全黑，用户无法再操作回来。与设置页滑块的
   lv_slider_set_range(slider, 5, 100) 一致。 */
#define SVC_BRIGHTNESS_MIN       (5)
#define SVC_BRIGHTNESS_MAX       (100)
#define SVC_BRIGHTNESS_DEFAULT   (25)

/* 下限 0（与亮度不同）：静音是合理的用户意图，而全黑屏会让用户没法操作回来。 */
#define SVC_VOLUME_MIN           (0)
#define SVC_VOLUME_MAX           (100)
#define SVC_VOLUME_DEFAULT       (50)

/* 拖动滑块会连续触发几十次 VALUE_CHANGED，而 NVS 分区只有 16 KB
   (partitions_16mb_s31.csv，为了给 otadata 腾 8 KB 从 24 KB 缩下来的)。每次停手
   写一次，而不是每个事件写一次。 */
#define SVC_PERSIST_DEBOUNCE_US  (500 * 1000)

/* 写面板的超时。给足但不无限等：这条路径可能在 LVGL 任务里跑，
   卡住会连带卡住界面。 */
#define SVC_PANEL_LOCK_TIMEOUT_MS (1000)

/* 缓存由 s_lock 保护：set() 在 LVGL 任务里跑，防抖回调在 esp_timer 任务里
   跑，两者访问同一份数据。不赌 int32 访问的原子性。 */
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_persist_timer;
bool svc_settings_ready;

static int  s_brightness = SVC_BRIGHTNESS_DEFAULT;
static bool s_brightness_dirty;
static int  s_volume = SVC_VOLUME_DEFAULT;
static bool s_volume_dirty;
static const char *s_language = "en";
static int32_t s_actions = SVC_ACTIONS_DEFAULT;
static bool s_charge_screen, s_screen_off;
static int s_lock_timeout = 120;
static uint16_t s_wallpaper_index;

static bool valid_lock_timeout(int seconds)
{
    return !seconds || seconds == 30 || seconds == 60 || seconds == 120 || seconds == 300;
}

/* 旧版允许重复：按手势列表顺序保留首个绑定，其他清空。 */
static int32_t unique_actions(int32_t value)
{
    unsigned seen = 0;
    for (unsigned i = 0; i < SVC_GESTURE_COUNT; ++i) {
        unsigned action = (value >> (i * 8)) & 0xFF;
        if (action == SVC_ACTION_NONE) continue;
        if (seen & (1U << action))
            value = (value & ~(0xFF << (i * 8))) | (SVC_ACTION_NONE << (i * 8));
        else seen |= 1U << action;
    }
    return value;
}

static bool valid_actions(int32_t value)
{
    if (value < 0 || (value & ~0xFFFFFF)) return false;
    for (unsigned i = 0; i < SVC_GESTURE_COUNT; ++i)
        if (((value >> (i * 8)) & 0xFF) >= SVC_ACTION_COUNT) return false;
    return true;
}

/* 存稳定字符串而不是 UI enum 序号，翻译表调整顺序不改变已保存设置。 */
static const char *known_language(const char *code)
{
    static const char *const codes[] = {"en", "zh", "ja", "ko"};
    if (!code) return NULL;
    for (unsigned i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i)
        if (strcmp(code, codes[i]) == 0) return codes[i];
    return NULL;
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

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool bright_dirty = s_brightness_dirty;
    bool vol_dirty    = s_volume_dirty;
    int  bright_value = s_brightness;
    int  vol_value    = s_volume;

    if (!bright_dirty && !vol_dirty) {
        xSemaphoreGive(s_lock);
        return;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        ESP_LOGW(TAG, "persist failed: %s, settings pending", esp_err_to_name(err));
        return;
    }

    esp_err_t bright_err = ESP_OK;
    esp_err_t vol_err    = ESP_OK;
    if (bright_dirty) {
        bright_err = nvs_set_i32(handle, SVC_NVS_KEY_BRIGHTNESS, bright_value);
    }
    if (vol_dirty) {
        vol_err = nvs_set_i32(handle, SVC_NVS_KEY_VOLUME, vol_value);
    }
    err = nvs_commit(handle);
    nvs_close(handle);

    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        /* dirty 保留 true，待下次用户改动时重新触发写入。不在此处自动重试：
           若 NVS 持续不可用，会变成无界重试循环。采用最佳努力持久化策略。 */
        ESP_LOGW(TAG, "commit failed: %s, settings pending", esp_err_to_name(err));
        return;
    }

    /* NVS 写入全程持同一把设置锁：恢复默认值不能被旧防抖快照覆盖。
       此区间不访问 BSP/LVGL，避免反向等待显示锁。 */
    if (bright_dirty && bright_err == ESP_OK && s_brightness == bright_value) {
        s_brightness_dirty = false;
        ESP_LOGI(TAG, "persisted brightness=%d", bright_value);
    }
    if (vol_dirty && vol_err == ESP_OK && s_volume == vol_value) {
        s_volume_dirty = false;
        ESP_LOGI(TAG, "persisted volume=%d", vol_value);
    }
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "persist done, brightness=%d volume=%d", bright_value, vol_value);
}

esp_err_t svc_init(void)
{
    if (svc_settings_ready) {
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
    int32_t stored_bright = SVC_BRIGHTNESS_DEFAULT;
    int32_t stored_vol    = SVC_VOLUME_DEFAULT;
    const char *stored_language = "en";
    int32_t stored_actions = SVC_ACTIONS_DEFAULT;
    bool stored_charge_screen = false;
    bool stored_screen_off = false;
    int stored_lock_timeout = 120;
    uint16_t stored_wallpaper = 0;
    nvs_handle_t handle;
    if (nvs_open(SVC_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        int32_t value = 0;
        if (nvs_get_i32(handle, SVC_NVS_KEY_BRIGHTNESS, &value) == ESP_OK) {
            stored_bright = value;
        } else {
            ESP_LOGI(TAG, "no stored brightness, using default %d",
                     SVC_BRIGHTNESS_DEFAULT);
        }
        if (nvs_get_i32(handle, SVC_NVS_KEY_VOLUME, &value) == ESP_OK) {
            stored_vol = value;
        } else {
            ESP_LOGI(TAG, "no stored volume, using default %d", SVC_VOLUME_DEFAULT);
        }
        char code[8] = {0};
        if (nvs_get_i32(handle, SVC_NVS_KEY_CHARGE_SCREEN, &value) == ESP_OK &&
            (value == 0 || value == 1)) stored_charge_screen = value != 0;
        if (nvs_get_i32(handle, SVC_NVS_KEY_SCREEN_OFF, &value) == ESP_OK)
            stored_screen_off = value == 1;
        if (nvs_get_i32(handle, SVC_NVS_KEY_LOCK_TIMEOUT, &value) == ESP_OK &&
            valid_lock_timeout(value)) stored_lock_timeout = value;
        if (nvs_get_i32(handle, SVC_NVS_KEY_WALLPAPER, &value) == ESP_OK &&
            value >= 0 && value <= UINT16_MAX) stored_wallpaper = (uint16_t)value;
        if (nvs_get_i32(handle, SVC_NVS_KEY_ACTIONS, &value) == ESP_OK && valid_actions(value))
            stored_actions = value;
        size_t code_size = sizeof(code);
        if (nvs_get_str(handle, SVC_NVS_KEY_LANGUAGE, code, &code_size) == ESP_OK) {
            const char *known = known_language(code);
            if (known) stored_language = known;
            else ESP_LOGW(TAG, "unknown stored language, using en");
        }
        nvs_close(handle);
    } else {
        ESP_LOGW(TAG, "nvs namespace unavailable, using defaults");
    }

    s_brightness       = clamp_brightness((int)stored_bright);
    s_brightness_dirty = false;
    s_volume           = clamp_volume((int)stored_vol);
    s_volume_dirty     = false;
    s_language         = stored_language;
    s_actions          = unique_actions(stored_actions);
    s_charge_screen    = stored_charge_screen;
    s_screen_off       = stored_screen_off;
    s_lock_timeout     = stored_lock_timeout;
    s_wallpaper_index  = stored_wallpaper;
    svc_settings_ready            = true;

    /* 保存值留在缓存；startup 首屏加载后渐亮，初始化阶段保持黑屏。 */
    if (apply_brightness(0) != ESP_OK) {
        ESP_LOGW(TAG, "could not keep startup display dark");
    }
    ESP_LOGI(TAG, "ready, brightness=%d volume=%d", s_brightness, s_volume);

    /* 时间：单独一个模块，但入口共用 svc_init()，因为调用方只该记一个初始化
       函数。放在最后是因为它不依赖上面任何东西（自己拉 I2C），而且失败不该
       影响已经恢复好的亮度——没有 RTC 的板子照样要能用。 */
    if (svc_time_init() != ESP_OK) {
        ESP_LOGW(TAG, "time service unavailable, clock will not persist");
    }
    return ESP_OK;
}

const char *svc_settings_language_get(void)
{
    if (!svc_settings_ready) return "en";
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const char *value = s_language;
    xSemaphoreGive(s_lock);
    return value;
}

svc_settings_action_t svc_settings_action_get(svc_settings_gesture_t gesture)
{
    if ((unsigned)gesture >= SVC_GESTURE_COUNT) return SVC_ACTION_DELETE_IMAGE;
    if (!svc_settings_ready) return (svc_settings_action_t)gesture;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    svc_settings_action_t action = (s_actions >> ((unsigned)gesture * 8)) & 0xFF;
    xSemaphoreGive(s_lock);
    return action;
}

esp_err_t svc_settings_action_set(svc_settings_gesture_t gesture, svc_settings_action_t action)
{
    if ((unsigned)gesture >= SVC_GESTURE_COUNT || (unsigned)action >= SVC_ACTION_COUNT)
        return ESP_ERR_INVALID_ARG;
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 一次保存整组映射，新绑定优先，清除其他手势的冲突动作。 */
    int32_t next = s_actions;
    for (unsigned i = 0; i < SVC_GESTURE_COUNT; ++i) {
        if (i != (unsigned)gesture && action != SVC_ACTION_NONE &&
            ((next >> (i * 8)) & 0xFF) == action)
            next = (next & ~(0xFF << (i * 8))) | (SVC_ACTION_NONE << (i * 8));
    }
    unsigned shift = (unsigned)gesture * 8;
    int32_t value = (next & ~(0xFF << shift)) | ((int32_t)action << shift);
    esp_err_t err = ESP_OK;
    if (value != s_actions) {
        nvs_handle_t handle;
        err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_i32(handle, SVC_NVS_KEY_ACTIONS, value);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err == ESP_OK) s_actions = value;
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t svc_settings_actions_clear(void)
{
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    int32_t value = 0;
    for (unsigned i = 0; i < SVC_GESTURE_COUNT; ++i)
        value |= (int32_t)SVC_ACTION_NONE << (i * 8);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (value != s_actions) {
        nvs_handle_t handle;
        err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_i32(handle, SVC_NVS_KEY_ACTIONS, value);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err == ESP_OK) s_actions = value;
    }
    xSemaphoreGive(s_lock);
    return err;
}

/* 在设置锁之外读取 OTA 快照，避免 OTA 初始化读取偏好时出现锁顺序反转。
   偏好不改变已启动通道；接收入口的会话所有者决定实际通道。 */
static bool transfer_receiving(void)
{
    svc_ota_status_t status = {0};
    return svc_ota_status_get(&status) == ESP_OK && status.state == SVC_OTA_STATE_RECEIVING;
}

static bool switch_get(const bool *cache)
{
    if (!svc_settings_ready) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool value = *cache;
    xSemaphoreGive(s_lock);
    return value;
}

static esp_err_t switch_set(const char *key, bool *cache, bool enabled)
{
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (enabled != *cache) {
        nvs_handle_t handle;
        err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_i32(handle, key, enabled ? 1 : 0);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err == ESP_OK) *cache = enabled;
    }
    xSemaphoreGive(s_lock);
    return err;
}

bool svc_settings_charge_screen_get(void) { return switch_get(&s_charge_screen); }

esp_err_t svc_settings_charge_screen_set(bool enabled)
{
    return switch_set(SVC_NVS_KEY_CHARGE_SCREEN, &s_charge_screen, enabled);
}

bool svc_settings_screen_off_get(void) { return switch_get(&s_screen_off); }

esp_err_t svc_settings_screen_off_set(bool enabled)
{
    return switch_set(SVC_NVS_KEY_SCREEN_OFF, &s_screen_off, enabled);
}

int svc_settings_lock_timeout_get(void)
{
    if (!svc_settings_ready) return 120;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int seconds = s_lock_timeout;
    xSemaphoreGive(s_lock);
    return seconds;
}

esp_err_t svc_settings_lock_timeout_set(int seconds)
{
    if (!valid_lock_timeout(seconds)) return ESP_ERR_INVALID_ARG;
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (seconds != s_lock_timeout) {
        nvs_handle_t handle;
        err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_i32(handle, SVC_NVS_KEY_LOCK_TIMEOUT, seconds);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err == ESP_OK) s_lock_timeout = seconds;
    }
    xSemaphoreGive(s_lock);
    return err;
}

uint16_t svc_settings_wallpaper_index_get(void)
{
    if (!svc_settings_ready) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint16_t index = s_wallpaper_index;
    xSemaphoreGive(s_lock);
    return index;
}

esp_err_t svc_settings_wallpaper_index_set(uint16_t index)
{
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (index != s_wallpaper_index) {
        nvs_handle_t handle;
        err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_i32(handle, SVC_NVS_KEY_WALLPAPER, index);
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err == ESP_OK) s_wallpaper_index = index;
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t svc_settings_reset(void)
{
    if (transfer_receiving()) return ESP_ERR_INVALID_STATE;
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_i32(handle, SVC_NVS_KEY_BRIGHTNESS, SVC_BRIGHTNESS_DEFAULT);
        if (err == ESP_OK) err = nvs_set_i32(handle, SVC_NVS_KEY_VOLUME, SVC_VOLUME_DEFAULT);
        if (err == ESP_OK) err = nvs_set_str(handle, SVC_NVS_KEY_LANGUAGE, "en");
        if (err == ESP_OK) err = nvs_set_i32(handle, SVC_NVS_KEY_ACTIONS, SVC_ACTIONS_DEFAULT);
        if (err == ESP_OK) err = nvs_set_i32(handle, SVC_NVS_KEY_CHARGE_SCREEN, 0);
        if (err == ESP_OK) err = nvs_set_i32(handle, SVC_NVS_KEY_SCREEN_OFF, 0);
        if (err == ESP_OK) err = nvs_set_i32(handle, SVC_NVS_KEY_LOCK_TIMEOUT, 120);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err == ESP_OK) {
        s_brightness = SVC_BRIGHTNESS_DEFAULT;
        s_volume = SVC_VOLUME_DEFAULT;
        s_language = "en";
        s_actions = SVC_ACTIONS_DEFAULT;
        s_charge_screen = false;
        s_screen_off = false;
        s_lock_timeout = 120;
        s_brightness_dirty = s_volume_dirty = false;
    }
    xSemaphoreGive(s_lock);
    if (err != ESP_OK) return err;
    /* 旧 timer 即使已唤醒，也只会看到干净的默认值；不停止后续新设置的 timer。 */
    if (apply_brightness(SVC_BRIGHTNESS_DEFAULT) != ESP_OK)
        ESP_LOGW(TAG, "default brightness saved; panel could not apply it yet");
    if (bsp_audio_set_volume(SVC_VOLUME_DEFAULT) != ESP_OK)
        ESP_LOGW(TAG, "default volume saved; codec not available yet");
    return ESP_OK;
}

esp_err_t svc_settings_language_set(const char *code)
{
    const char *value = known_language(code);
    if (!value) return ESP_ERR_INVALID_ARG;
    if (!svc_settings_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (strcmp(value, s_language) == 0) {
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(SVC_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, SVC_NVS_KEY_LANGUAGE, value);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err == ESP_OK) s_language = value;
    xSemaphoreGive(s_lock);
    if (err == ESP_OK) ESP_LOGI(TAG, "persisted language=%s", value);
    else ESP_LOGW(TAG, "language not saved: %s", esp_err_to_name(err));
    return err;
}

int svc_settings_brightness_get(void)
{
    if (!svc_settings_ready) {
        return SVC_BRIGHTNESS_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_brightness;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_brightness_transient(int percent)
{
    if(percent<SVC_BRIGHTNESS_MIN || percent>SVC_BRIGHTNESS_MAX) return ESP_ERR_INVALID_ARG;
    return apply_brightness(percent);
}

esp_err_t svc_settings_brightness_startup_apply(int progress)
{
    if (progress < 0 || progress > 100) return ESP_ERR_INVALID_ARG;
    int target = svc_settings_brightness_get();
    esp_err_t err = apply_brightness(target * progress / 100);
    if (err == ESP_OK && progress == 100)
        ESP_LOGI(TAG, "startup brightness restored=%d", target);
    /* 实际点亮后才取消 OTA 回滚；渐亮过程不修改缓存或触发 NVS 写入。 */
    if (err == ESP_OK && progress == 100 && svc_ota_mark_valid() != ESP_OK)
        ESP_LOGW(TAG, "could not confirm this boot, rollback may trigger on reset");
    return err;
}

esp_err_t svc_settings_brightness_set(int percent)
{
    if (!svc_settings_ready) {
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

int svc_settings_volume_get(void)
{
    if (!svc_settings_ready) {
        return SVC_VOLUME_DEFAULT;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int value = s_volume;
    xSemaphoreGive(s_lock);
    return value;
}

esp_err_t svc_settings_volume_set(int percent)
{
    if (!svc_settings_ready) {
        /* 与亮度不同，这里直接返回错误：亮度那条降级路径的意义是「存储坏了
           也要能调背光」，而音量目前根本没有硬件出口，没有可降级的动作。 */
        ESP_LOGW(TAG, "svc not ready, volume ignored");
        return ESP_ERR_INVALID_STATE;
    }
    int value = clamp_volume(percent);

    /* 写进 codec。失败只警告不返回错误：音频还没 init 过（bsp_audio_init() 是播放方
       负责调的）时这里必然失败，而那时用户在设置页拖音量条仍然应该被记住 —— 下次
       真的放声音时会带上这个值。 */
    esp_err_t vol_err = bsp_audio_set_volume(value);
    if (vol_err != ESP_OK) {
        ESP_LOGW(TAG, "codec volume not applied (%s), value stored", esp_err_to_name(vol_err));
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = (value != s_volume);
    s_volume = value;
    if (changed) {
        s_volume_dirty = true;
    }
    xSemaphoreGive(s_lock);

    if (changed) {
        esp_timer_stop(s_persist_timer);
        esp_timer_start_once(s_persist_timer, SVC_PERSIST_DEBOUNCE_US);
    }
    return ESP_OK;
}
