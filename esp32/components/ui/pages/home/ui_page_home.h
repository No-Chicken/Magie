/*
 * ui_page_home —— 主页：全屏壁纸 + 顶部下拉设置栏。
 *
 * 职责只有两件：壁纸左右轮播，以及把 lv_lib_sheet 抽屉和
 * ui_page_home_panel 面板装到一起。抽屉怎么跟手在 common/lv_lib_sheet.*，
 * 面板里有什么控件在 pages/ui_page_home_panel.*。
 *
 * 壁纸张数不设上限（能显示目录里全部的静态图），解码走 ui_wallpaper 的滑动窗口
 * 缓存 —— 相邻切换零解码，内存预算固定 1.27 MB。见 common/ui_wallpaper.h。
 */
#pragma once

#include <stdint.h>

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_home;

/* 快捷入口已点击、配对页尚在展开；此时也不能被充电页抢占。 */
bool ui_page_home_pairing_pending(void);
bool ui_page_home_is_locked(void);
/* 短触摸只显示锁提示，全黑时不响应，调用方位于 LVGL 任务或持显示锁。 */
void ui_page_home_touch_wake(void);
bool ui_page_home_sleep_ready(void);
/* 已锁屏且「休眠息屏」让画面全黑。 */
bool ui_page_home_is_dark(void);
/* LVGL 任务中关闭抽屉并锁定；动画未停稳时返回 false，调用方下轮重试。 */
bool ui_page_home_lock(void);
/* Reopen the app hall inside the same vertical drawer after a guest exits. */
void ui_page_home_open_app_hall(void);

#ifdef __cplusplus
}
#endif

extern const lv_lib_pm_page_t ui_page_pairing;
