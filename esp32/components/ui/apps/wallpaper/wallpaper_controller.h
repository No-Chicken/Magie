#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "bsp_wallpaper_image.h"
#include "lvgl.h"

typedef enum {
    WALLPAPER_CACHE_EMPTY = 0,
    WALLPAPER_CACHE_LOADING,
    WALLPAPER_CACHE_READY,
    WALLPAPER_CACHE_FAILED,
    WALLPAPER_CACHE_STALE
} wallpaper_cache_entry_state_t;

typedef struct {
    bsp_wallpaper_image_t image;
    const lv_image_dsc_t *descriptor;
    uint32_t item_id;
    uint8_t media_kind;
    char name[APP_UI_WALLPAPER_NAME_BYTES];
    char blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
    wallpaper_cache_entry_state_t state;
    bool custom;
} wallpaper_cache_entry_t;

typedef struct {
    wallpaper_cache_entry_t entries[APP_UI_WALLPAPER_PAGE_ITEMS];
    uint32_t desired_item_ids[APP_UI_WALLPAPER_PAGE_ITEMS];
    uint8_t desired_count;
    uint8_t warm_cursor;
    uint32_t generation;
    bool warming;
    bool warm_scheduled;
    bool any_failed;
} wallpaper_image_cache_t;

_Static_assert(
    APP_UI_WALLPAPER_PAGE_ITEMS == 4U,
    "wallpaper full cache assumes four total visible items");
_Static_assert(
    BSP_WALLPAPER_RGB565_BYTES == 434312U,
    "wallpaper PSRAM budget assumes canonical RGB565 size");

void wallpaper_controller_build(lv_obj_t *screen);
void wallpaper_controller_destroy(void);
void wallpaper_controller_enter(void);
void wallpaper_controller_leave(void);
void wallpaper_controller_state(const app_ui_msg_t *message);
bool wallpaper_controller_render_icon(lv_obj_t *parent);
