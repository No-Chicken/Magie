/*
 * ui_page_home_panel —— 下拉栏里的内容（磨砂背板 + 蓝牙/关机按钮 +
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
 * @param sheet_content  lv_lib_sheet_get_content() 的返回值
 * @return 磨砂背板对象（传给 ui_page_home_panel_set_blur()）；失败返回 NULL
 */
lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content);

/**
 * @brief 开关背景模糊。
 *
 * 拖动过程中关掉、停稳后打开：整屏软件模糊在 S3 上不便宜，跟手阶段要把
 * 每帧开销让给位置更新。关掉的实现是把 blur_radius 设为 0，LVGL 在
 * lv_draw_blur() 入口就会提前返回，等于零成本。
 *
 * 无 PSRAM 的板子上显示是 PARTIAL 模式，模糊会有条带接缝，此时本函数
 * 不开模糊（内部查 lv_display_get_render_mode() 判断）。
 */
void ui_page_home_panel_set_blur(lv_obj_t *panel, bool on);

/**
 * @brief 更新电量显示。由 ui.c 的 ui_poll_timer 在 LVGL 任务里调用。
 *
 * 面板不在当前页时是安全的空操作（内部静态指针为 NULL）。
 */
void ui_page_home_panel_set_battery(int32_t percent);

/**
 * @brief 清空模块内的 widget 指针。页面 destroy() 时必须调用。
 *
 * screen 被销毁后那些指针就是野指针，而电量 setter 可能随时被队列驱动调用。
 */
void ui_page_home_panel_reset(void);

#ifdef __cplusplus
}
#endif
