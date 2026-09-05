/*
 * ui_page_charge —— 插上 USB 时的充电屏。
 *
 * 环形进度条 + 中心一个呼吸的大闪电，没有文字也没有按钮：电量靠环的长度和颜色
 * （红/黄/绿三档）表达，充电与否靠闪电动不动表达。左右滑退出，和主页换壁纸同一套
 * 手势语言。
 *
 * 统一经 enter/back 进入退出：插线返回原页面，空闲超时则返回主页并清空返回栈。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_charge;

/** 在 LVGL 上下文进入充电页；idle=true 表示空闲超时，false 表示插线。
 *  当前已是充电页则无操作，保留最初进入原因。 */
esp_err_t ui_page_charge_enter(bool idle);

/** 在 LVGL 上下文退出当前充电页；非充电页无操作。
 *  KEY / 手势 / 拔线共用，按进入原因选择回 Home 清栈或返回原页。 */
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
 * charging 为假但线还插着 = 充满了，此时停掉呼吸动画让闪电定住 —— 这是页面上
 * 唯一区分「正在充」和「充满了」的信号。
 */
void ui_page_charge_set_charging(bool charging);

#ifdef __cplusplus
}
#endif
