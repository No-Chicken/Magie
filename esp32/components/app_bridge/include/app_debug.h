/*
 * EEDB 调试桥在 svc 与 ui 之间的接缝，只在开发固件（CONFIG_MAGIE_EEDB）里存在。
 *
 * - 触摸注入队列：svc_eedb 按手势时间线写入，ui 的虚拟 pointer indev 每次读取取出一个点。
 * - ui 能力注册：截屏、控件树、页面名都要碰 LVGL，由 ui 在启动时注册，svc 经这里调用，
 *   svc 因此仍不依赖 LVGL。回调自己取显示锁。
 */
#pragma once

#include "sdkconfig.h"

#if CONFIG_MAGIE_EEDB
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_DEBUG_TOUCH_QUEUE 16

typedef struct {
    bool pressed;
    int16_t x, y;
} app_debug_touch_t;

/* 队列满返回 ESP_ERR_NO_MEM。 */
esp_err_t app_debug_touch_push(const app_debug_touch_t *point);
/* 有点时取出并返回 true；否则 out 保持上一次的状态。 */
bool app_debug_touch_pop(app_debug_touch_t *out);
void app_debug_touch_clear(void);

typedef struct {
    /* 把当前屏幕抓成 RGB565（小端）写入 pixels（w*h），w/h 为显示分辨率。 */
    esp_err_t (*capture)(uint16_t *pixels, int32_t w, int32_t h);
    /* 可点击控件写成 JSON，length 返回写入长度。敏感画面与截图都返回 ESP_ERR_NOT_ALLOWED。 */
    esp_err_t (*ui_tree)(char *out, size_t capacity, unsigned max_nodes, size_t *length);
    /* 当前页面名写入 out（0 结尾）。 */
    esp_err_t (*page)(char *out, size_t capacity);
} app_debug_ui_t;

void app_debug_ui_register(const app_debug_ui_t *ops);
const app_debug_ui_t *app_debug_ui_get(void);

/* 电脑在线标志：svc_eedb 每收到一帧刷新，ui 的 DEV 角标据此变色。 */
void app_debug_host_seen(void);
bool app_debug_host_active(void);

#ifdef __cplusplus
}
#endif
#endif
