/*
 * ui_page_gif —— 全屏播放 storage 分区里那段预编码动画。
 *
 * 页面上只有长按退出，没有别的交互：一帧的时间预算（40 ms）里解码和渲染已经
 * 占掉 ~28 ms，放不下第二个会重绘的东西。
 *
 * 分区里没有 bank 是正常状态（出厂设备、手机还没传过东西），此时画一行占位
 * 文字，长按照样能退出。
 *
 * bank 怎么生成：tools/gif_to_bank_compressed.py
 * bank 怎么刷进去：tools/flash_gif_banks.py
 */
#pragma once

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t ui_page_gif;

#ifdef __cplusplus
}
#endif
