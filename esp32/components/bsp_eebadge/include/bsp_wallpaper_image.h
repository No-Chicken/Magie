#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "lvgl.h"

#define BSP_WALLPAPER_WIDTH 466U
#define BSP_WALLPAPER_HEIGHT 466U
#define BSP_WALLPAPER_RGB565_BYTES 434312U
#define BSP_WALLPAPER_BLOB_KEY_BYTES 32U

typedef struct {
    /* pixels are converted from stored RGB565-LE to panel byte order */
    void *pixels;
    size_t bytes;
    lv_image_dsc_t descriptor;
} bsp_wallpaper_image_t;

static inline bool bsp_wallpaper_image_is_loaded(
    const bsp_wallpaper_image_t *image)
{
    return image != NULL && image->pixels != NULL;
}

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image);
void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image);
