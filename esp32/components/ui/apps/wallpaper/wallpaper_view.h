#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gesture_router.h"
#include "lvgl.h"

#define WALLPAPER_VIEW_ITEM_COUNT 4U
#define WALLPAPER_VIEW_TITLE_BYTES 32U
#define WALLPAPER_VIEW_STATUS_BYTES 24U
#define WALLPAPER_VIEW_DETAIL_BYTES 48U

typedef struct {
    uint32_t item_id;
    bool enabled;
    bool placeholder;
    const lv_image_dsc_t *image;
    char title[WALLPAPER_VIEW_TITLE_BYTES];
} wallpaper_view_item_t;

typedef struct {
    wallpaper_view_item_t items[WALLPAPER_VIEW_ITEM_COUNT];
    const lv_image_dsc_t *fullscreen_image;
    uint8_t item_count;
    uint8_t transfer_percent;
    bool transfer_visible;
    bool fullscreen_available;
    char fullscreen_title[WALLPAPER_VIEW_TITLE_BYTES];
    char status[WALLPAPER_VIEW_STATUS_BYTES];
    char detail[WALLPAPER_VIEW_DETAIL_BYTES];
} wallpaper_view_render_data_t;

typedef struct {
    void (*select)(uint32_t item_id, void *context);
    void (*gesture)(ui_gesture_t direction, void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} wallpaper_view_callbacks_t;

bool wallpaper_view_render_icon(lv_obj_t *parent);
bool wallpaper_view_render_gallery(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks);
bool wallpaper_view_render_fullscreen(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks);
void wallpaper_view_set_hold_progress(bool active, uint8_t percent);
void wallpaper_view_stop(void);
