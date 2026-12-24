/*
 * svc_settings：用户设置项的唯一所有者。
 * RAM 缓存保存当前值，通过 BSP 应用硬件设置，通过 NVS 持久化。
 * UI 只依赖设置接口，不感知硬件型号或存储实现。
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 自动充电屏保：默认关闭，关闭仅影响页面导航，设置立即持久化。 */
bool svc_settings_charge_screen_get(void);
esp_err_t svc_settings_charge_screen_set(bool enabled);

/** 锁屏后熄灭屏幕并只认按键唤醒，默认关闭，沿用自动锁屏时间。 */
bool svc_settings_screen_off_get(void);
esp_err_t svc_settings_screen_off_set(bool enabled);

/** 自动锁屏秒数：30/60/120/300，0 为从不；默认 120，同步保存成功后生效。 */
int svc_settings_lock_timeout_get(void);
esp_err_t svc_settings_lock_timeout_set(int seconds);

/** 首页上次显示的静态图片编号，从 0 开始。切图时同步保存，以便硬件关机后恢复。 */
uint16_t svc_settings_wallpaper_index_get(void);
esp_err_t svc_settings_wallpaper_index_set(uint16_t index);

/**
 * @brief 初始化服务层：初始化 NVS、读回设置，显示保持 0% 等待 startup 渐亮。幂等。
 *
 * 必须在 bsp_display_start() 之后、ui_init() 之前调用：
 *  - 之后，因为它要写面板亮度，需要显示栈已经就绪；
 *  - 之前，因为页面 build() 会读这里的值。
 *
 * 本函数拥有 nvs_flash_init()。工程里没有别处做这件事，不要假设已经有人做过。
 */
esp_err_t svc_init(void);

/**
 * @brief 读当前亮度百分比（5..100）。
 *
 * 读 RAM 缓存，不访问硬件，可在页面 build() 中直接调用。
 * @return 当前亮度；svc 尚未初始化时返回默认值 25（而不是错误码——调用方
 *         是页面构建代码，它需要一个能直接用的数值）。
 */
int svc_settings_brightness_get(void);

/** startup 渐亮进度（0..100）：按保存亮度应用硬件，不修改缓存或 NVS。
 * 进度达到 100 且面板写入成功后确认本次 OTA 启动。
 */
esp_err_t svc_settings_brightness_transient(int percent);
esp_err_t svc_settings_brightness_startup_apply(int progress);

/**
 * @brief 设亮度：立即应用到面板，并防抖持久化到 NVS。
 *
 * 入参自动钳制到 5..100。可从任意任务调用（内部取显示锁，该锁是递归的，
 * 所以从已持锁的 LVGL 回调里调用也安全）。
 *
 * svc 尚未初始化（NVS/mutex/timer 创建失败）时，仍会钳制入参并把值应用到
 * 面板，只是不写缓存、不置 dirty、不排持久化定时器——这些在 svc 未就绪时
 * 都不可用。也就是说这条路径下亮度可调但不会被记住，重启后仍是默认值。
 *
 * @return 面板写入的结果；面板写失败时缓存不更新（缓存必须反映硬件真实状态）。
 */
esp_err_t svc_settings_brightness_set(int percent);

/**
 * @brief 读当前音量百分比（0..100）。
 *
 * 读 RAM 缓存，不访问硬件，可在页面 build() 中直接调用。
 * @return 当前音量；svc 尚未初始化时返回默认值 50。
 */
int svc_settings_volume_get(void);

/**
 * @brief 设音量：更新缓存并防抖持久化到 NVS。
 *
 * 入参自动钳制到 0..100。可从任意任务调用。
 *
 * 会真的写进 ES8311。但音频链路要有人先 bsp_audio_init() 过才存在，而那是播放方的事，
 * 不是设置页的事 —— 所以在还没放过声音的情况下调这个函数，值只会被记下来，等下次真的
 * 出声时生效。这种情况只警告，不返回错误：用户拖了音量条就该被记住。
 *
 * 音量下限是 0 而不是像亮度那样的 5：静音是合理的用户意图，而全黑屏不是。
 *
 * @return ESP_OK；svc 未就绪时返回 ESP_ERR_INVALID_STATE（值不会被记住）。
 */
esp_err_t svc_settings_volume_set(int percent);

/** 当前语言稳定码（en/zh/ja/ko）；返回只读静态字符串，未初始化时为 en。 */
const char *svc_settings_language_get(void);

/** 保存语言到 NVS，提交成功后才更新缓存；不依赖 UI 枚举或 LVGL。
 * 语言为低频点击操作，同步提交，使切换后立即重启也能恢复。
 * 不支持的代码返回 INVALID_ARG，存储失败保留本次运行的缓存并返回实际错误。
 * NVS 不是可回滚事务，写入后报错时 Flash 可能已有新值，重启以读回值为准。
 */
esp_err_t svc_settings_language_set(const char *code);


/* 数值为持久化协议的一部分，新增项只能追加，不能重排。 */
typedef enum {
    SVC_GESTURE_KEY_DOUBLE = 0,
    SVC_GESTURE_KEY_LONG = 1,
    SVC_GESTURE_HOME_HOLD = 2,
    SVC_GESTURE_COUNT
} svc_settings_gesture_t;
typedef enum {
    SVC_ACTION_DELETE_IMAGE = 0,
    SVC_ACTION_LOCK_SCREEN = 1,
    SVC_ACTION_SHOW_GIF = 2,
    SVC_ACTION_NONE = 3, /* 未绑定；已有动作的存储 ID 保持不变 */
    SVC_ACTION_COUNT
} svc_settings_action_t;

/** 主页操作映射；同步保存成功后生效，新绑定会清除其他手势的相同动作。 */
svc_settings_action_t svc_settings_action_get(svc_settings_gesture_t gesture);
esp_err_t svc_settings_action_set(svc_settings_gesture_t gesture, svc_settings_action_t action);

/** 恢复亮度 25、音量 50、语言 en、锁屏 120 秒和默认交互映射，关闭充电屏保和休眠息屏，保留素材。保存成功后更新缓存。
 * 不清空 NVS 分区、不重启；调用方负责刷新语言和页面。
 * 返回持久化结果；保存后硬件应用失败只记录警告，默认值仍在下次启动应用。
 */
esp_err_t svc_settings_reset(void);

/** 一次保存全部手势为未绑定；保存失败保留运行时映射，其他设置不变。 */
esp_err_t svc_settings_actions_clear(void);

#ifdef __cplusplus
}
#endif
