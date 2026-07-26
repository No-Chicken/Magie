#include "wallpaper_state.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

static bool page_supports_hold(wallpaper_page_t page)
{
    return page == WALLPAPER_PAGE_GALLERY ||
           page == WALLPAPER_PAGE_FULLSCREEN;
}

void wallpaper_state_init(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->page = WALLPAPER_PAGE_APP_HOME;
    state->ble_lifecycle = APP_UI_WALLPAPER_BLE_CLOSED;
    state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_IDLE;
}

static void clear_page_items(wallpaper_state_t *state)
{
    state->item_count = 0U;
    memset(state->items, 0, sizeof(state->items));
}

bool wallpaper_state_set_repository_page(
    wallpaper_state_t *state, uint16_t total_count,
    uint16_t custom_capacity, uint16_t page_offset,
    const app_ui_wallpaper_item_t *items, size_t item_count)
{
    if (state == NULL ||
        item_count > APP_UI_WALLPAPER_PAGE_ITEMS ||
        (item_count != 0U && items == NULL) ||
        page_offset > total_count ||
        item_count > (size_t)(total_count - page_offset)) {
        return false;
    }
    state->total_count = total_count;
    state->custom_capacity = custom_capacity;
    state->page_offset = page_offset;
    clear_page_items(state);
    for (size_t index = 0U; index < item_count; ++index) {
        state->items[index] = items[index];
        state->items[index].name[APP_UI_WALLPAPER_NAME_BYTES - 1U] = '\0';
        state->items[index]
            .blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES - 1U] = '\0';
    }
    state->item_count = (uint8_t)item_count;
    return true;
}

bool wallpaper_state_open_app(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_APP_HOME) {
        return false;
    }
    state->page = WALLPAPER_PAGE_GALLERY;
    return true;
}

bool wallpaper_state_back_home(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY) {
        return false;
    }
    state->page = WALLPAPER_PAGE_APP_HOME;
    wallpaper_state_cancel_hold(state);
    return true;
}

bool wallpaper_state_back_to_gallery(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_FULLSCREEN) {
        return false;
    }
    state->page = WALLPAPER_PAGE_GALLERY;
    wallpaper_state_cancel_hold(state);
    return true;
}

bool wallpaper_state_select_item(
    wallpaper_state_t *state, uint32_t item_id)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY ||
        item_id == WALLPAPER_NO_ITEM_ID) {
        return false;
    }
    for (uint8_t index = 0U; index < state->item_count; ++index) {
        if (state->items[index].item_id == item_id &&
            state->items[index].available != 0U) {
            state->selected_item_id = item_id;
            state->page = WALLPAPER_PAGE_FULLSCREEN;
            wallpaper_state_cancel_hold(state);
            return true;
        }
    }
    return false;
}

bool wallpaper_state_next_page(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY ||
        (uint32_t)state->page_offset +
                APP_UI_WALLPAPER_PAGE_ITEMS >=
            state->total_count) {
        return false;
    }
    state->page_offset = (uint16_t)(
        state->page_offset + APP_UI_WALLPAPER_PAGE_ITEMS);
    clear_page_items(state);
    return true;
}

bool wallpaper_state_previous_page(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_GALLERY ||
        state->page_offset == 0U) {
        return false;
    }
    state->page_offset =
        state->page_offset > APP_UI_WALLPAPER_PAGE_ITEMS
            ? (uint16_t)(
                  state->page_offset - APP_UI_WALLPAPER_PAGE_ITEMS)
            : 0U;
    clear_page_items(state);
    return true;
}

static bool valid_passkey(const char *passkey_text)
{
    if (passkey_text == NULL || passkey_text[0] == '\0') {
        return true;
    }
    for (size_t index = 0U;
         index < APP_UI_WALLPAPER_PASSKEY_BYTES - 1U;
         ++index) {
        if (passkey_text[index] == '\0' ||
            !isdigit((unsigned char)passkey_text[index])) {
            return false;
        }
    }
    return passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES - 1U] == '\0';
}

bool wallpaper_state_set_ble_status(
    wallpaper_state_t *state, uint8_t lifecycle, uint8_t status,
    const char *passkey_text, uint16_t error_code)
{
    if (state == NULL ||
        lifecycle > APP_UI_WALLPAPER_BLE_STOPPING ||
        status > APP_UI_WALLPAPER_BLE_STATUS_ERROR ||
        error_code > APP_UI_WALLPAPER_ERROR_INTERNAL ||
        !valid_passkey(passkey_text)) {
        return false;
    }
    state->ble_lifecycle = lifecycle;
    state->ble_status = status;
    state->error_code = error_code;
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    if (passkey_text != NULL && passkey_text[0] != '\0') {
        memcpy(state->passkey_text, passkey_text,
               APP_UI_WALLPAPER_PASSKEY_BYTES - 1U);
    }
    return true;
}

bool wallpaper_state_set_transfer_status(
    wallpaper_state_t *state, uint32_t received_bytes,
    uint32_t total_bytes, uint16_t error_code)
{
    if (state == NULL ||
        error_code > APP_UI_WALLPAPER_ERROR_INTERNAL ||
        (total_bytes == 0U && received_bytes != 0U) ||
        received_bytes > total_bytes) {
        return false;
    }
    state->transfer_received_bytes = received_bytes;
    state->transfer_total_bytes = total_bytes;
    state->error_code = error_code;
    if (error_code != APP_UI_WALLPAPER_ERROR_NONE) {
        state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_ERROR;
    } else {
        state->ble_status =
            total_bytes == 0U
                ? APP_UI_WALLPAPER_BLE_STATUS_READY
                : APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    }
    return true;
}

void wallpaper_state_clear_transient(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->ble_lifecycle = APP_UI_WALLPAPER_BLE_CLOSED;
    state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_IDLE;
    state->error_code = 0U;
    state->transfer_received_bytes = 0U;
    state->transfer_total_bytes = 0U;
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    wallpaper_state_cancel_hold(state);
}

bool wallpaper_state_begin_hold(wallpaper_state_t *state)
{
    if (state == NULL || !page_supports_hold(state->page) ||
        state->hold_active) {
        return false;
    }
    state->hold_active = true;
    state->hold_ready = false;
    state->hold_elapsed_ms = 0U;
    return true;
}

bool wallpaper_state_update_hold(wallpaper_state_t *state,
                                 uint32_t elapsed_ms)
{
    if (state == NULL || !page_supports_hold(state->page) ||
        !state->hold_active) {
        return false;
    }
    state->hold_elapsed_ms =
        elapsed_ms < WALLPAPER_HOLD_DURATION_MS
            ? elapsed_ms
            : WALLPAPER_HOLD_DURATION_MS;
    state->hold_ready = elapsed_ms >= WALLPAPER_HOLD_DURATION_MS;
    return true;
}

bool wallpaper_state_release_hold(wallpaper_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const bool ready = state->hold_ready;
    const wallpaper_page_t page = state->page;
    wallpaper_state_cancel_hold(state);
    if (!ready) {
        return true;
    }
    if (page == WALLPAPER_PAGE_FULLSCREEN) {
        state->page = WALLPAPER_PAGE_GALLERY;
    } else {
        state->page = WALLPAPER_PAGE_APP_HOME;
    }
    return true;
}

void wallpaper_state_cancel_hold(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->hold_active = false;
    state->hold_ready = false;
    state->hold_elapsed_ms = 0U;
}

uint8_t wallpaper_state_hold_percent(const wallpaper_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return 0U;
    }
    return state->hold_elapsed_ms >= WALLPAPER_HOLD_DURATION_MS
               ? 100U
               : (uint8_t)((state->hold_elapsed_ms * 100U) /
                           WALLPAPER_HOLD_DURATION_MS);
}
