#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "bsp_wallpaper_image.h"
#include "lvgl.h"

typedef struct {
    bsp_wallpaper_image_t image;
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
    bool loaded;
    bool custom;
} wallpaper_image_slot_t;

typedef struct {
    wallpaper_image_slot_t current;
    wallpaper_image_slot_t neighbor;
    int8_t neighbor_direction;
} wallpaper_carousel_buffers_t;

void wallpaper_controller_build(lv_obj_t *screen);
void wallpaper_controller_destroy(void);
void wallpaper_controller_enter(void);
void wallpaper_controller_leave(void);
void wallpaper_controller_state(const app_ui_msg_t *message);
bool wallpaper_controller_render_icon(lv_obj_t *parent);
