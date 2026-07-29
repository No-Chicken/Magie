#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gesture_router.h"
#include "lvgl.h"

#define WALLPAPER_VIEW_TITLE_BYTES 32U
#define WALLPAPER_VIEW_STATUS_BYTES 24U
#define WALLPAPER_VIEW_DETAIL_BYTES 48U
#define WALLPAPER_VIEW_DIRECTION_LOCK_PX 12
#define WALLPAPER_VIEW_COMMIT_PX 80
#define WALLPAPER_VIEW_DELETE_REVEAL_PX 72
#define WALLPAPER_VIEW_SETTLE_MS 220U

typedef struct {
    int32_t start_x;
    int32_t start_y;
    int32_t offset;
    int8_t navigation_direction;
    uint8_t axis;
} wallpaper_view_drag_t;

typedef enum {
    WALLPAPER_VIEW_DRAG_UNDECIDED = 0,
    WALLPAPER_VIEW_DRAG_HORIZONTAL,
    WALLPAPER_VIEW_DRAG_VERTICAL
} wallpaper_view_drag_axis_t;

typedef struct {
    int32_t start_offset;
    int32_t target_offset;
    uint32_t duration_ms;
    bool completed;
} wallpaper_view_settle_t;

typedef struct {
    const lv_image_dsc_t *current_image;
    const lv_image_dsc_t *neighbor_image;
    uint32_t current_item_id;
    uint32_t neighbor_item_id;
    uint16_t focused_index;
    uint16_t total_count;
    int8_t neighbor_direction;
    uint8_t transfer_percent;
    uint8_t delete_state;
    bool transfer_visible;
    bool empty;
    bool delete_blocked;
    bool transition_active;
    bool neighbor_failed;
    bool status_visible;
    char title[WALLPAPER_VIEW_TITLE_BYTES];
    char status[WALLPAPER_VIEW_STATUS_BYTES];
    char detail[WALLPAPER_VIEW_DETAIL_BYTES];
} wallpaper_view_render_data_t;

typedef struct {
    bool (*swipe_begin)(int8_t direction, void *context);
    void (*transition_complete)(uint32_t item_id, void *context);
    void (*transition_cancel)(uint32_t item_id, void *context);
    void (*delete_reveal)(void *context);
    void (*delete_tap)(void *context);
    void (*delete_close)(void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} wallpaper_view_callbacks_t;

void wallpaper_view_drag_begin(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y);
wallpaper_view_drag_axis_t wallpaper_view_drag_update(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y);
wallpaper_view_settle_t wallpaper_view_drag_settle(
    const wallpaper_view_drag_t *drag, bool complete,
    int32_t width);
bool wallpaper_view_render_icon(lv_obj_t *parent);
bool wallpaper_view_render_carousel(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks);
void wallpaper_view_set_hold_progress(bool active, uint8_t percent);
void wallpaper_view_stop(void);
