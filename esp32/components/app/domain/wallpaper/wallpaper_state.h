#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WALLPAPER_HOLD_DURATION_MS 2000U
#define WALLPAPER_NO_SELECTION SIZE_MAX

typedef enum {
    WALLPAPER_PAGE_APP_HOME = 0,
    WALLPAPER_PAGE_GALLERY,
    WALLPAPER_PAGE_FULLSCREEN
} wallpaper_page_t;

typedef struct {
    wallpaper_page_t page;
    size_t selected_index;
    bool hold_active;
    bool hold_ready;
    uint32_t hold_elapsed_ms;
} wallpaper_state_t;

void wallpaper_state_init(wallpaper_state_t *state);
bool wallpaper_state_open_app(wallpaper_state_t *state);
bool wallpaper_state_back_home(wallpaper_state_t *state);
bool wallpaper_state_select(wallpaper_state_t *state, size_t index,
                            size_t item_count);
bool wallpaper_state_begin_hold(wallpaper_state_t *state);
bool wallpaper_state_update_hold(wallpaper_state_t *state,
                                 uint32_t elapsed_ms);
bool wallpaper_state_release_hold(wallpaper_state_t *state);
void wallpaper_state_cancel_hold(wallpaper_state_t *state);
uint8_t wallpaper_state_hold_percent(const wallpaper_state_t *state);
