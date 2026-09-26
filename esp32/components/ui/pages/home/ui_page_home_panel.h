/*
 * ui_page_home_panel —— 下拉栏里的内容（透明背板 + 蓝牙/关机按钮 +
 * 亮度/音量滑块 + 电量）。
 *
 * 单独一个文件而不是塞进 ui_page_home.c：页面负责「壁纸轮播 + 装配抽屉」，
 * 面板负责「面板里有什么控件、点了怎么办」，两件事的改动原因不同。抽屉机制
 * 本身又在 common/lv_lib_sheet.*，三层各自独立。
 *
 * 这不是一个 lv_lib_pm 页面，只是 ui_page_home 的私有子模块，所以不导出
 * lv_lib_pm_page_t。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 在抽屉的内容容器里建出面板全部控件。
 *
 * @param sheet_content  lv_lib_sheet_get_top_content() 的返回值
 * @param open_transfer  Home 提供的统一接收页入口，NULL 表示不响应蓝牙按钮
 * @return 磨砂背板对象（传给 ui_page_home_panel_set_blur()）；失败返回 NULL
 */
lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content, void (*open_transfer)(void));

/**
 * @brief 开关背板的半透明「透明」效果。
 */
void ui_page_home_panel_set_blur(bool on);

/** 打开快捷面板时同步服务设置；不会触发滑块的用户操作回调。 */
void ui_page_home_panel_sync_settings(void);

/**
 * @brief 更新电量显示。由 ui.c 的 ui_poll_timer 在 LVGL 任务里调用。
 *
 * 面板不在当前页时是安全的空操作（内部静态指针为 NULL）。
 */
void ui_page_home_panel_set_battery(int32_t percent);

/**
 * @brief 更新充电状态。由 ui.c 的 APP_EVT_CHARGING_CHANGED 分支调用。
 *
 * 和电量分成两个 setter 而不是合成一个：两者来自不同通道（百分比是 5 s 轮询的
 * 快照，充电是插拔时才发的广播），频率和时机都不一样，合并会迫使一边替另一边
 * 编造当前值。图标由两者共同决定，模块内部各存一份最近值。
 *
 * 充电时图标转绿并以 250 ms 逐档循环，营造电量在涨的感觉。
 */
void ui_page_home_panel_set_charging(bool charging);

/**
 * @brief 清空模块内的 widget 指针。页面 destroy() 时必须调用。
 *
 * screen 被销毁后那些指针就是野指针，而电量 setter 可能随时被队列驱动调用。
 */
void ui_page_home_panel_reset(void);

#ifdef __cplusplus
}
#endif
