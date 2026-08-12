/*
 * ui_images —— 编入固件的图片资源声明。
 *
 * 这些 .c 文件由 tools/convert_wallpaper.py 生成，不要手改；换壁纸就换
 * SquareLine 里的源图、重新导出、重跑脚本。
 *
 * 三张产品壁纸始终编入固件，并由 wallpaper_asset_registry 通过稳定 key 查找。
 */
#pragma once

#include "lvgl.h"
#ifdef __cplusplus
extern "C" {
#endif

LV_IMAGE_DECLARE(img_wallpaper_1);
LV_IMAGE_DECLARE(img_wallpaper_2);
LV_IMAGE_DECLARE(img_wallpaper_3);

#ifdef __cplusplus
}
#endif
