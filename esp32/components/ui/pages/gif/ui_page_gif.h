/*
 * ui_page_gif —— 全屏播放 storage 分区里那段预编码动画。
 *
 * 左右滑动切换动画，长按退出，KEY 双击进入素材删除浮层。浮层期间暂停播放，
 * 缩略图只解第一帧，不增加动画页的持续渲染负担。
 *
 * 目录中没有动画时显示占位，长按仍可退出。
 * 单个 GIF 用 tools/cli/assets.py push 追加，也可先 encode 再 push --kind anim。
 * flash 接受 pack 生成的整套素材镜像，不能直接写入单个 bank。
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
