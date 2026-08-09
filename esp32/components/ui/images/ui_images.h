/*
 * ui_images —— 编入固件的图片资源声明。
 *
 * 这些 .c 文件由 tools/convert_wallpaper.py 生成，不要手改；换壁纸就换
 * SquareLine 里的源图、重新导出、重跑脚本。
 *
 * 三张壁纸受 CONFIG_EEBADGE_UI_DEMO_WALLPAPERS 控制（每张 434312 字节，编译
 * 和烧录都慢）。关掉时连声明一起消失，这样"忘了加 #if 就用了壁纸"会在编译期
 * 报未声明，而不是留到链接期报未定义符号——后者的报错信息离现场远得多。
 */
#pragma once

#include "lvgl.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

#if CONFIG_EEBADGE_UI_DEMO_WALLPAPERS
LV_IMAGE_DECLARE(img_wallpaper_1);
LV_IMAGE_DECLARE(img_wallpaper_2);
LV_IMAGE_DECLARE(img_wallpaper_3);
#endif

#ifdef __cplusplus
}
#endif
