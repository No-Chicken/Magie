/*
 * ui_page_charge —— 空闲时的充电展示页。
 *
 * 充电中空闲 15 秒后进入，只有边缘电量环和中间的闪电，没有文字也没有按钮。电量靠
 * 环的长度和颜色表达，充电中闪电呼吸、脉冲流过，充满后全部静止。30 秒无操作变暗，
 * 10 分钟后全黑，触摸唤醒；期间不自动锁屏。左右滑或拔线退出，回主页并清空返回栈。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_charge;

/** 在 LVGL 上下文进入充电页；当前已是充电页则无操作。 */
esp_err_t ui_page_charge_enter(void);

/** 在 LVGL 上下文退出当前充电页；非充电页无操作。KEY / 手势 / 拔线共用。 */
void ui_page_charge_back(lv_lib_pm_dir_t dir);

/**
 * @brief 更新百分比。由 ui.c 的轮询定时器在 LVGL 任务里调用。
 *
 * 和面板的同名 setter 一样：页面不在场时是安全的空操作。
 */
void ui_page_charge_set_battery(int32_t percent);

/**
 * @brief 更新充电状态。由 ui.c 的 APP_EVT_CHARGING_CHANGED 分支调用。
 *
 * charging 决定闪电是否呼吸、脉冲是否流动；full 决定环是否整圈绿色。
 * 两者都假（过温、故障停充）时保持当前电量，动效停住。
 */
void ui_page_charge_set_charging(bool charging, bool full);

#ifdef __cplusplus
}
#endif
