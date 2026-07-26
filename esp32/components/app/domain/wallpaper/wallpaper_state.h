#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eebadge/events/ui_state.h"

#define WALLPAPER_HOLD_DURATION_MS 2000U
#define WALLPAPER_NO_ITEM_ID 0U

typedef enum {
    WALLPAPER_PAGE_APP_HOME = 0,
    WALLPAPER_PAGE_GALLERY,
    WALLPAPER_PAGE_FULLSCREEN
} wallpaper_page_t;

typedef struct {
    wallpaper_page_t page;
    uint32_t selected_item_id;
    uint32_t transfer_received_bytes;
    uint32_t transfer_total_bytes;
    uint16_t total_count;
    uint16_t custom_capacity;
    uint16_t page_offset;
    uint16_t error_code;
    uint8_t item_count;
    uint8_t ble_lifecycle;
    uint8_t ble_status;
    char passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES];
    app_ui_wallpaper_item_t items[APP_UI_WALLPAPER_PAGE_ITEMS];
    bool hold_active;
    bool hold_ready;
    uint32_t hold_elapsed_ms;
} wallpaper_state_t;

void wallpaper_state_init(wallpaper_state_t *state);
bool wallpaper_state_set_repository_page(
    wallpaper_state_t *state, uint16_t total_count,
    uint16_t custom_capacity, uint16_t page_offset,
    const app_ui_wallpaper_item_t *items, size_t item_count);
bool wallpaper_state_open_app(wallpaper_state_t *state);
bool wallpaper_state_back_home(wallpaper_state_t *state);
bool wallpaper_state_back_to_gallery(wallpaper_state_t *state);
bool wallpaper_state_select_item(
    wallpaper_state_t *state, uint32_t item_id);
bool wallpaper_state_next_page(wallpaper_state_t *state);
bool wallpaper_state_previous_page(wallpaper_state_t *state);
bool wallpaper_state_set_ble_status(
    wallpaper_state_t *state, uint8_t lifecycle, uint8_t status,
    const char *passkey_text, uint16_t error_code);
bool wallpaper_state_set_transfer_status(
    wallpaper_state_t *state, uint32_t received_bytes,
    uint32_t total_bytes, uint16_t error_code);
void wallpaper_state_clear_transient(wallpaper_state_t *state);
bool wallpaper_state_begin_hold(wallpaper_state_t *state);
bool wallpaper_state_update_hold(wallpaper_state_t *state,
                                 uint32_t elapsed_ms);
bool wallpaper_state_release_hold(wallpaper_state_t *state);
void wallpaper_state_cancel_hold(wallpaper_state_t *state);
uint8_t wallpaper_state_hold_percent(const wallpaper_state_t *state);
