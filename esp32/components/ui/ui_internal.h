#pragma once
#include "lvgl.h"
/* UI 生命周期内部入口；初始化按原顺序注册事件和启动轮询。
 * 回归通过 app_bridge 的注册回调触发事件，轮询始终由 LVGL 上下文调用。 */
void ui_events_register(void);
void ui_poll_timer(lv_timer_t *);
