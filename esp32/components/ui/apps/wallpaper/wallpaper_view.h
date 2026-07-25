#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct {
    void (*select)(uint8_t index, void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} wallpaper_view_callbacks_t;

bool wallpaper_view_render_icon(lv_obj_t *parent);
bool wallpaper_view_render_gallery(lv_obj_t *parent,
                                   const wallpaper_view_callbacks_t *callbacks);
bool wallpaper_view_render_fullscreen(
    lv_obj_t *parent, uint8_t selected_index,
    const wallpaper_view_callbacks_t *callbacks);
void wallpaper_view_set_hold_progress(bool active, uint8_t percent);
void wallpaper_view_stop(void);
