#include "wallpaper_state.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

static void clear_page_items(wallpaper_state_t *state)
{
    state->item_count = 0U;
    memset(state->items, 0, sizeof(state->items));
}

static void clear_transition(wallpaper_state_t *state)
{
    state->transition_direction = 0;
    state->transition_active = false;
    state->transition_target_visible_index =
        state->total_count == 0U
            ? WALLPAPER_NO_VISIBLE_INDEX
            : state->focused_visible_index;
}

static void clear_focus(wallpaper_state_t *state)
{
    state->focused_item_id = WALLPAPER_NO_ITEM_ID;
    state->focused_visible_index = 0U;
}

void wallpaper_state_init(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->page = WALLPAPER_PAGE_HOME;
    state->transition_target_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
    state->ble_lifecycle = APP_UI_WALLPAPER_BLE_CLOSED;
    state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_IDLE;
}

bool wallpaper_state_is_empty(const wallpaper_state_t *state)
{
    return state == NULL || state->total_count == 0U;
}

static bool item_is_focusable(
    const app_ui_wallpaper_item_t *item)
{
    return item != NULL &&
           item->item_id != WALLPAPER_NO_ITEM_ID &&
           item->available != 0U;
}

static bool find_item(
    const app_ui_wallpaper_item_t *items, size_t item_count,
    uint32_t item_id, size_t *index_out)
{
    if (items == NULL || item_id == WALLPAPER_NO_ITEM_ID) {
        return false;
    }
    for (size_t index = 0U; index < item_count; ++index) {
        if (item_is_focusable(&items[index]) &&
            items[index].item_id == item_id) {
            if (index_out != NULL) {
                *index_out = index;
            }
            return true;
        }
    }
    return false;
}

static bool find_first_available(
    const app_ui_wallpaper_item_t *items, size_t item_count,
    size_t *index_out)
{
    if (items == NULL) {
        return false;
    }
    for (size_t index = 0U; index < item_count; ++index) {
        if (item_is_focusable(&items[index])) {
            if (index_out != NULL) {
                *index_out = index;
            }
            return true;
        }
    }
    return false;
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

    app_ui_wallpaper_item_t bounded[APP_UI_WALLPAPER_PAGE_ITEMS] = {0};
    for (size_t index = 0U; index < item_count; ++index) {
        bounded[index] = items[index];
        bounded[index].name[APP_UI_WALLPAPER_NAME_BYTES - 1U] = '\0';
        bounded[index]
            .blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES - 1U] = '\0';
    }

    if (total_count == 0U) {
        state->total_count = 0U;
        state->custom_capacity = custom_capacity;
        state->page_offset = 0U;
        clear_page_items(state);
        clear_focus(state);
        clear_transition(state);
        return true;
    }

    if (state->transition_active &&
        state->transition_target_visible_index < total_count) {
        const uint16_t target_page_offset = (uint16_t)(
            state->transition_target_visible_index -
            state->transition_target_visible_index %
                APP_UI_WALLPAPER_PAGE_ITEMS);
        if (page_offset != target_page_offset) {
            return false;
        }
        if (state->transition_target_visible_index < page_offset) {
            return false;
        }
        const uint16_t target_window_index = (uint16_t)(
            state->transition_target_visible_index - page_offset);
        if (target_window_index >= item_count ||
            !item_is_focusable(&bounded[target_window_index])) {
            return false;
        }
    }

    size_t focused_window_index = 0U;
    const bool retains_focus = find_item(
        bounded, item_count, state->focused_item_id,
        &focused_window_index);
    size_t first_available_index = 0U;
    const bool has_first_available = find_first_available(
        bounded, item_count, &first_available_index);
    const bool transition_target_valid =
        state->transition_active &&
        state->transition_target_visible_index < total_count;
    if ((!state->transition_active ||
         !transition_target_valid) &&
        !retains_focus && !has_first_available) {
        return false;
    }

    state->total_count = total_count;
    state->custom_capacity = custom_capacity;
    state->page_offset = page_offset;
    clear_page_items(state);
    memcpy(state->items, bounded, sizeof(bounded));
    state->item_count = (uint8_t)item_count;

    if (state->transition_active) {
        if (state->transition_target_visible_index >= total_count) {
            clear_transition(state);
            if (retains_focus) {
                state->focused_visible_index =
                    (uint16_t)(page_offset + focused_window_index);
            } else {
                state->focused_item_id =
                    bounded[first_available_index].item_id;
                state->focused_visible_index =
                    (uint16_t)(page_offset + first_available_index);
                clear_transition(state);
            }
        }
        return true;
    }

    state->focused_item_id =
        bounded[retains_focus
                    ? focused_window_index
                    : first_available_index]
            .item_id;
    state->focused_visible_index =
        (uint16_t)(
            page_offset +
            (retains_focus
                 ? focused_window_index
                 : first_available_index));
    clear_transition(state);
    return true;
}

bool wallpaper_state_set_repository_page_after_delete(
    wallpaper_state_t *state, uint16_t deleted_visible_index,
    uint16_t total_count, uint16_t custom_capacity,
    uint16_t page_offset,
    const app_ui_wallpaper_item_t *items, size_t item_count)
{
    if (state == NULL) {
        return false;
    }
    if (total_count == 0U) {
        return wallpaper_state_set_repository_page(
            state, total_count, custom_capacity, page_offset,
            items, item_count);
    }
    const uint16_t focused_index =
        deleted_visible_index < total_count
            ? deleted_visible_index
            : (uint16_t)(total_count - 1U);
    if (focused_index < page_offset) {
        return false;
    }
    const uint16_t relative_index =
        (uint16_t)(focused_index - page_offset);
    if (relative_index >= item_count ||
        items == NULL ||
        !item_is_focusable(&items[relative_index])) {
        return false;
    }
    wallpaper_state_t next = *state;
    next.focused_item_id = WALLPAPER_NO_ITEM_ID;
    next.transition_active = false;
    if (!wallpaper_state_set_repository_page(
            &next, total_count, custom_capacity, page_offset,
            items, item_count)) {
        return false;
    }
    next.focused_item_id = next.items[relative_index].item_id;
    next.focused_visible_index = focused_index;
    clear_transition(&next);
    *state = next;
    return true;
}

bool wallpaper_state_open_app(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_HOME) {
        return false;
    }
    state->page = WALLPAPER_PAGE_CAROUSEL;
    return true;
}

bool wallpaper_state_back_home(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_CAROUSEL) {
        return false;
    }
    state->page = WALLPAPER_PAGE_HOME;
    wallpaper_state_cancel_transition(state);
    wallpaper_state_cancel_hold(state);
    return true;
}

static bool focus(wallpaper_state_t *state, int8_t direction)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_CAROUSEL ||
        wallpaper_state_is_empty(state) || state->transition_active) {
        return false;
    }
    wallpaper_state_cancel_hold(state);
    state->transition_target_visible_index =
        direction > 0
            ? (uint16_t)(
                  (state->focused_visible_index + 1U) %
                  state->total_count)
            : (uint16_t)(
                  (state->focused_visible_index +
                   state->total_count - 1U) %
                  state->total_count);
    state->transition_direction = direction;
    state->transition_active = true;
    return true;
}

bool wallpaper_state_focus_next(wallpaper_state_t *state)
{
    return focus(state, 1);
}

bool wallpaper_state_focus_previous(wallpaper_state_t *state)
{
    return focus(state, -1);
}

bool wallpaper_state_finish_transition(
    wallpaper_state_t *state, uint32_t target_item_id)
{
    if (state == NULL || !state->transition_active ||
        target_item_id == WALLPAPER_NO_ITEM_ID ||
        state->transition_target_visible_index <
            state->page_offset) {
        return false;
    }
    const uint16_t relative_index = (uint16_t)(
        state->transition_target_visible_index -
        state->page_offset);
    if (relative_index >= state->item_count ||
        !item_is_focusable(&state->items[relative_index]) ||
        state->items[relative_index].item_id != target_item_id) {
        return false;
    }
    state->focused_item_id = target_item_id;
    state->focused_visible_index =
        state->transition_target_visible_index;
    clear_transition(state);
    return true;
}

void wallpaper_state_cancel_transition(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    clear_transition(state);
}

bool wallpaper_state_select_item(
    wallpaper_state_t *state, uint32_t item_id)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_CAROUSEL ||
        item_id == WALLPAPER_NO_ITEM_ID) {
        return false;
    }
    if (state->transition_active) {
        if (item_id == state->focused_item_id) {
            wallpaper_state_cancel_transition(state);
            return true;
        }
        return wallpaper_state_finish_transition(state, item_id);
    }
    size_t item_index = 0U;
    if (!find_item(
            state->items, state->item_count, item_id,
            &item_index)) {
        return false;
    }
    state->focused_item_id = item_id;
    state->focused_visible_index =
        (uint16_t)(state->page_offset + item_index);
    clear_transition(state);
    wallpaper_state_cancel_hold(state);
    return true;
}

static bool valid_six_digit_passkey(const char *passkey_text)
{
    if (passkey_text == NULL) {
        return false;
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
    const char *passkey_text, uint16_t error_code,
    uint16_t rebind_error_code, uint8_t rebind_state,
    uint8_t rebind_seconds_remaining)
{
    const bool shows_passkey =
        rebind_state == APP_UI_WALLPAPER_REBIND_ARMED ||
        rebind_state == APP_UI_WALLPAPER_REBIND_PAIRING;
    if (state == NULL ||
        lifecycle > APP_UI_WALLPAPER_BLE_STOPPING ||
        status > APP_UI_WALLPAPER_BLE_STATUS_ERROR ||
        error_code > APP_UI_WALLPAPER_ERROR_DELETE_FAILED ||
        rebind_state > APP_UI_WALLPAPER_REBIND_TERMINAL ||
        (shows_passkey && !valid_six_digit_passkey(passkey_text))) {
        return false;
    }
    state->ble_lifecycle = lifecycle;
    state->ble_status = status;
    state->error_code = error_code;
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    if (shows_passkey) {
        memcpy(state->passkey_text, passkey_text,
               APP_UI_WALLPAPER_PASSKEY_BYTES - 1U);
    }
    state->rebind_error_code =
        rebind_state == APP_UI_WALLPAPER_REBIND_TERMINAL
            ? rebind_error_code
            : 0U;
    state->rebind_state = rebind_state;
    state->rebind_seconds_remaining = shows_passkey
        ? (rebind_seconds_remaining > 30U
               ? 30U
               : rebind_seconds_remaining)
        : 0U;
    return true;
}

bool wallpaper_state_set_transfer_status(
    wallpaper_state_t *state, uint32_t received_bytes,
    uint32_t total_bytes, uint16_t error_code)
{
    if (state == NULL ||
        error_code > APP_UI_WALLPAPER_ERROR_DELETE_FAILED ||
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
    state->error_code = APP_UI_WALLPAPER_ERROR_NONE;
    state->transfer_received_bytes = 0U;
    state->transfer_total_bytes = 0U;
    state->delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
    state->delete_refresh_pending = false;
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    state->rebind_error_code = 0U;
    state->rebind_state = APP_UI_WALLPAPER_REBIND_IDLE;
    state->rebind_seconds_remaining = 0U;
    wallpaper_state_cancel_transition(state);
    wallpaper_state_cancel_hold(state);
}

bool wallpaper_state_begin_hold(wallpaper_state_t *state)
{
    if (state == NULL || state->page != WALLPAPER_PAGE_CAROUSEL ||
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
    if (state == NULL || state->page != WALLPAPER_PAGE_CAROUSEL ||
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
    wallpaper_state_cancel_hold(state);
    if (ready) {
        state->page = WALLPAPER_PAGE_HOME;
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

void wallpaper_state_pointer_moved(wallpaper_state_t *state)
{
    wallpaper_state_cancel_hold(state);
}

void wallpaper_state_pointer_cancelled(wallpaper_state_t *state)
{
    wallpaper_state_cancel_hold(state);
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
