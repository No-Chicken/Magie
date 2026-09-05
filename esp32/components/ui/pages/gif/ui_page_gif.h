/*
 * ui_page_gif —— 全屏播放 storage 分区里那段预编码动画。
 *
 * 左右滑动切换动画，长按退出，KEY 双击进入素材删除浮层。浮层期间暂停播放，
 * 缩略图只解第一帧，不增加动画页的持续渲染负担。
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
/* 仅在当前 GIF 页、持有 LVGL 锁时调用。 */
void ui_page_gif_open_delete(void);
void ui_page_gif_reload(void);

#ifdef __cplusplus
}
#endif
