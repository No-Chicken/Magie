#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eebadge/events/ui_state.h"

#define WALLPAPER_HOLD_DURATION_MS 2000U
#define WALLPAPER_NO_ITEM_ID 0U
#define WALLPAPER_NO_VISIBLE_INDEX UINT16_MAX

typedef enum {
    WALLPAPER_PAGE_HOME = 0,
    WALLPAPER_PAGE_CAROUSEL
} wallpaper_page_t;

typedef struct {
    wallpaper_page_t page;
    uint32_t focused_item_id;
    uint16_t focused_visible_index;
    uint16_t transition_target_visible_index;
    int8_t transition_direction;
    bool transition_active;
    uint16_t delete_visible_index;
    bool delete_refresh_pending;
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
    uint16_t rebind_error_code;
    uint8_t rebind_state;
    uint8_t rebind_seconds_remaining;
} wallpaper_state_t;

void wallpaper_state_init(wallpaper_state_t *state);
bool wallpaper_state_is_empty(const wallpaper_state_t *state);
bool wallpaper_state_set_repository_page(
    wallpaper_state_t *state, uint16_t total_count,
    uint16_t custom_capacity, uint16_t page_offset,
    const app_ui_wallpaper_item_t *items, size_t item_count);
bool wallpaper_state_set_repository_page_after_delete(
    wallpaper_state_t *state, uint16_t deleted_visible_index,
    uint16_t total_count, uint16_t custom_capacity,
    uint16_t page_offset,
    const app_ui_wallpaper_item_t *items, size_t item_count);
bool wallpaper_state_open_app(wallpaper_state_t *state);
bool wallpaper_state_back_home(wallpaper_state_t *state);
bool wallpaper_state_select_item(
    wallpaper_state_t *state, uint32_t item_id);
bool wallpaper_state_focus_next(wallpaper_state_t *state);
bool wallpaper_state_focus_previous(wallpaper_state_t *state);
bool wallpaper_state_finish_transition(
    wallpaper_state_t *state, uint32_t target_item_id);
void wallpaper_state_cancel_transition(wallpaper_state_t *state);
bool wallpaper_state_set_ble_status(
    wallpaper_state_t *state, uint8_t lifecycle, uint8_t status,
    const char *passkey_text, uint16_t error_code,
    uint16_t rebind_error_code, uint8_t rebind_state,
    uint8_t rebind_seconds_remaining);
bool wallpaper_state_set_transfer_status(
    wallpaper_state_t *state, uint32_t received_bytes,
    uint32_t total_bytes, uint16_t error_code);
void wallpaper_state_clear_transient(wallpaper_state_t *state);
bool wallpaper_state_begin_hold(wallpaper_state_t *state);
bool wallpaper_state_update_hold(wallpaper_state_t *state,
                                 uint32_t elapsed_ms);
bool wallpaper_state_release_hold(wallpaper_state_t *state);
void wallpaper_state_cancel_hold(wallpaper_state_t *state);
void wallpaper_state_pointer_moved(wallpaper_state_t *state);
void wallpaper_state_pointer_cancelled(wallpaper_state_t *state);
uint8_t wallpaper_state_hold_percent(const wallpaper_state_t *state);
