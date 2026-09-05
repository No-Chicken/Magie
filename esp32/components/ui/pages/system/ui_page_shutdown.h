/*
 * ui_page_shutdown —— 滑动关机确认页。
 *
 * 关机是不可撤销的，所以下拉面板的关机按钮不直接调 svc_power_off()，而是
 * lv_lib_pm_push() 到这一页：一次误触只会推开这一页，✕ 一按就回到原来那页
 * （push/pop 而不是 goto，正因为「返回」要回到来处）。
 *
 * 交互照 assets/原型.png 第三屏：红色胶囊轨道 + 左端的圆形关机旋钮，
 * 往右滑到底才真关机；轨道下方一个独立的黑色 ✕ 取消。
 */
#pragma once

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_shutdown;

#ifdef __cplusplus
}
#endif
