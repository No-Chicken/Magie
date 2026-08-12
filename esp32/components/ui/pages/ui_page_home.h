/*
 * ui_page_home —— 主页：全屏壁纸 + 顶部下拉设置栏。
 *
 * 职责只有两件：壁纸左右轮播，以及把 lv_lib_sheet 抽屉和
 * ui_page_home_panel 面板装到一起。抽屉怎么跟手在 common/lv_lib_sheet.*，
 * 面板里有什么控件在 pages/ui_page_home_panel.*。
 */
#pragma once

#include "app_events.h"
#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_home;
void ui_page_home_state(const app_ui_msg_t *message);

#ifdef __cplusplus
}
#endif
