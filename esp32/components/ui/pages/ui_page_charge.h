/*
 * ui_page_charge —— 插上 USB 时的充电屏。
 *
 * 交互照 assets/原型.png 第六屏：环形进度条 + 中心的大闪电 + 百分比 + 状态文字。
 * 左右滑退出（和主页换壁纸同一套手势语言），所以这一页上没有任何按钮。
 *
 * 用 push 进来、pop 出去：拔线时要回到插线前所在的那一页，而不是固定回主页。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_charge;

/**
 * @brief 更新百分比。由 ui.c 的轮询定时器在 LVGL 任务里调用。
 *
 * 和面板的同名 setter 一样：页面不在场时是安全的空操作。
 */
void ui_page_charge_set_battery(int32_t percent);

/**
 * @brief 更新充电状态。由 ui.c 的 APP_EVT_CHARGING_CHANGED 分支调用。
 *
 * charging 为假但线还插着 = 充满了。此时停掉呼吸动画、环画满、文字换成
 * 「充电完成」—— 否则「正在充」和「充满了」看起来一模一样。
 */
void ui_page_charge_set_charging(bool charging);

#ifdef __cplusplus
}
#endif
