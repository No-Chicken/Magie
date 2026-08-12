#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

const lv_image_dsc_t *wallpaper_asset_registry_find(
    const char *asset_key);

#ifdef __cplusplus
}
#endif
