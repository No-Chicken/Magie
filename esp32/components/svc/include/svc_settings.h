/*
 * svc_settings — 用户设置项的唯一所有者。
 *
 * 存在的理由：设置项是「有当前值的状态」，状态需要有唯一所有者。在此之前
 * 亮度的唯一存储位置是面板本身，页面每次构建都要去问硬件，而且掉电即失。
 *
 * 本模块拥有 RAM 缓存，向下调 BSP 应用到硬件、调 NVS 持久化。调用方（UI）
 * 因此不需要知道面板型号，也不需要知道设置存在哪里。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化服务层：初始化 NVS、读回设置、立即应用到硬件。幂等。
 *
 * 必须在 bsp_display_start() 之后、ui_init() 之前调用：
 *  - 之后，因为它要写面板亮度，需要显示栈已经就绪；
 *  - 之前，因为页面 build() 会读这里的值。
 *
 * Runtime NVS initialization is owned by app_main. If it failed, this service
 * remains usable with RAM defaults and simply does not persist changes.
 */
esp_err_t svc_init(void);

/** Set once at boot before svc_init(). */
void svc_set_persistence_available(bool available);

/**
 * @brief 读当前亮度百分比（5..100）。
 *
 * 读 RAM 缓存，不访问硬件，可在页面 build() 中直接调用。
 * @return 当前亮度；svc 尚未初始化时返回默认值 100（而不是错误码——调用方
 *         是页面构建代码，它需要一个能直接用的数值）。
 */
int svc_settings_brightness_get(void);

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

#ifdef __cplusplus
}
#endif
