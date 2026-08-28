#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 UI：i18n、页面管理器、各页面、轮询数据的 lv_timer 和
 *        app 事件 handler，然后显示开机页。调用时必须持着 LVGL 锁。
 */
void ui_init(void);

#ifdef __cplusplus
}
#endif
