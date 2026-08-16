#include "wallpaper_state.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

static bool item_is_valid(const app_ui_wallpaper_item_t *item)
{
    return item != NULL && item->item_id != WALLPAPER_NO_ITEM_ID &&
           item->available != 0U &&
           item->kind <= APP_UI_WALLPAPER_ITEM_CUSTOM &&
           (item->media_kind == APP_UI_WALLPAPER_MEDIA_STATIC ||
            item->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION);
}

static bool slot_is_valid(
    const app_ui_wallpaper_slot_t *slot, uint16_t total_count)
{
    return slot != NULL && slot->valid == 1U &&
           slot->reserved == 0U &&
           slot->visible_index < total_count &&
           item_is_valid(&slot->item);
}

static bool slot_identity_equal(
    const app_ui_wallpaper_slot_t *left,
    const app_ui_wallpaper_slot_t *right)
{
    return left->visible_index == right->visible_index &&
           left->item.item_id == right->item.item_id;
}

static bool carousel_is_valid(
    const app_ui_wallpaper_carousel_state_t *carousel)
{
    if (carousel == NULL) {
        return false;
    }
    if (carousel->total_count == 0U) {
        return carousel->previous.valid == 0U &&
               carousel->current.valid == 0U &&
               carousel->next.valid == 0U &&
               carousel->selected_item_id == WALLPAPER_NO_ITEM_ID &&
               carousel->transition_active == 0U;
    }
    if (carousel->catalog_revision == 0U ||
        !slot_is_valid(&carousel->previous, carousel->total_count) ||
        !slot_is_valid(&carousel->current, carousel->total_count) ||
        !slot_is_valid(&carousel->next, carousel->total_count) ||
        carousel->selected_item_id != carousel->current.item.item_id ||
        carousel->selected_visible_index !=
            carousel->current.visible_index) {
        return false;
    }

    const uint16_t selected = carousel->selected_visible_index;
    const uint16_t expected_previous = (uint16_t)(
        (selected + carousel->total_count - 1U) %
        carousel->total_count);
    const uint16_t expected_next = (uint16_t)(
        (selected + 1U) % carousel->total_count);
    if (carousel->previous.visible_index != expected_previous ||
        carousel->next.visible_index != expected_next) {
        return false;
    }
    if (carousel->total_count == 1U) {
        if (!slot_identity_equal(&carousel->previous,
                                 &carousel->current) ||
            !slot_identity_equal(&carousel->next,
                                 &carousel->current)) {
            return false;
        }
    } else if (carousel->total_count == 2U) {
        if (!slot_identity_equal(&carousel->previous,
                                 &carousel->next) ||
            slot_identity_equal(&carousel->previous,
                                &carousel->current)) {
            return false;
        }
    } else if (slot_identity_equal(&carousel->previous,
                                   &carousel->current) ||
               slot_identity_equal(&carousel->next,
                                   &carousel->current) ||
               slot_identity_equal(&carousel->previous,
                                   &carousel->next)) {
        return false;
    }

    if (carousel->transition_active != 0U) {
        const app_ui_wallpaper_slot_t *target = NULL;
        if (carousel->transition_direction == 1) {
            target = &carousel->next;
        } else if (carousel->transition_direction == -1) {
            target = &carousel->previous;
        } else {
            return false;
        }
        return carousel->transition_target_item_id ==
                   target->item.item_id &&
               carousel->transition_target_visible_index ==
                   target->visible_index;
    }
    return carousel->transition_direction == 0 &&
           carousel->transition_target_item_id ==
               carousel->selected_item_id &&
           carousel->transition_target_visible_index ==
               carousel->selected_visible_index;
}

static void normalize_carousel(
    app_ui_wallpaper_carousel_state_t *carousel)
{
    if (carousel->total_count == 0U) {
        carousel->selected_visible_index =
            WALLPAPER_NO_VISIBLE_INDEX;
        carousel->transition_target_visible_index =
            WALLPAPER_NO_VISIBLE_INDEX;
        return;
    }
    app_ui_wallpaper_slot_t *slots[] = {
        &carousel->previous, &carousel->current, &carousel->next};
    for (size_t index = 0U; index < 3U; ++index) {
        slots[index]->item.name[APP_UI_WALLPAPER_NAME_BYTES - 1U] = '\0';
        slots[index]->item
            .blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES - 1U] = '\0';
    }
}

void wallpaper_state_init(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    state->page = WALLPAPER_PAGE_HOME;
    state->carousel.selected_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->carousel.transition_target_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
    state->ble_lifecycle = APP_UI_WALLPAPER_BLE_CLOSED;
    state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_IDLE;
    state->navigation.selection.visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->navigation.selection.reason =
        APP_UI_WALLPAPER_SELECTION_INITIAL;
    state->navigation.selection.reserved = 0U;
    state->navigation.receipt.target_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->navigation.receipt.projecting = 0U;
    state->navigation.receipt.result = APP_UI_WALLPAPER_NAV_NONE;
    state->navigation.receipt.reason =
        APP_UI_WALLPAPER_NAV_REASON_NONE;
    state->navigation.receipt.observed_reason =
        APP_UI_WALLPAPER_NAV_REASON_NONE;
    state->navigation.receipt.reserved = 0U;
    state->navigation.projection.current_visible_index =
        WALLPAPER_NO_VISIBLE_INDEX;
    state->navigation.projection.status =
        APP_UI_WALLPAPER_PROJECTION_NONE;
    state->navigation.projection.reason =
        APP_UI_WALLPAPER_NAV_REASON_NONE;
    state->navigation.query.result =
        APP_UI_WALLPAPER_NAV_QUERY_NONE;
    state->navigation.query.reason =
        APP_UI_WALLPAPER_NAV_REASON_NONE;
    state->navigation.query.reserved[0] = 0U;
    state->navigation.query.reserved[1] = 0U;
}

bool wallpaper_state_is_empty(const wallpaper_state_t *state)
{
    return state == NULL || state->carousel.total_count == 0U;
}

bool wallpaper_state_set_carousel(
    wallpaper_state_t *state,
    const app_ui_wallpaper_carousel_state_t *carousel)
{
    if (!wallpaper_state_set_projected_carousel(state, carousel)) {
        return false;
    }
    app_ui_wallpaper_committed_selection_t *selection =
        &state->navigation.selection;
    const bool identity_changed =
        selection->item_id != state->carousel.selected_item_id;
    if (identity_changed && state->carousel.total_count != 0U) {
        ++selection->generation;
        if (selection->generation == 0U) {
            ++selection->generation;
        }
    }
    selection->item_id = state->carousel.selected_item_id;
    selection->catalog_revision = state->carousel.catalog_revision;
    selection->visible_index = state->carousel.total_count == 0U
        ? WALLPAPER_NO_VISIBLE_INDEX
        : state->carousel.selected_visible_index;
    selection->reason = APP_UI_WALLPAPER_SELECTION_INITIAL;
    selection->reserved = 0U;
    return true;
}

bool wallpaper_state_set_projected_carousel(
    wallpaper_state_t *state,
    const app_ui_wallpaper_carousel_state_t *carousel)
{
    if (state == NULL || !carousel_is_valid(carousel)) {
        return false;
    }
    app_ui_wallpaper_carousel_state_t next = *carousel;
    normalize_carousel(&next);
    state->carousel = next;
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
    if (state == NULL || wallpaper_state_is_empty(state) ||
        state->carousel.transition_active != 0U ||
        (direction != -1 && direction != 1)) {
        return false;
    }
    const app_ui_wallpaper_slot_t *target = direction > 0
        ? &state->carousel.next : &state->carousel.previous;
    if (target->valid == 0U) {
        return false;
    }
    wallpaper_state_cancel_hold(state);
    state->carousel.transition_target_item_id = target->item.item_id;
    state->carousel.transition_target_visible_index =
        target->visible_index;
    state->carousel.transition_direction = direction;
    state->carousel.transition_active = 1U;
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
    return state != NULL && state->carousel.transition_active != 0U &&
           target_item_id != WALLPAPER_NO_ITEM_ID &&
           state->carousel.transition_target_item_id == target_item_id;
}

void wallpaper_state_cancel_transition(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->carousel.transition_active = 0U;
    state->carousel.transition_direction = 0;
    state->carousel.transition_target_item_id =
        state->carousel.selected_item_id;
    state->carousel.transition_target_visible_index =
        state->carousel.total_count == 0U
            ? WALLPAPER_NO_VISIBLE_INDEX
            : state->carousel.selected_visible_index;
}

bool wallpaper_state_select_item(
    wallpaper_state_t *state, uint32_t item_id)
{
    if (state == NULL || item_id == WALLPAPER_NO_ITEM_ID ||
        wallpaper_state_is_empty(state)) {
        return false;
    }
    if (item_id == state->carousel.selected_item_id) {
        const bool changed = state->carousel.transition_active != 0U;
        wallpaper_state_cancel_transition(state);
        return changed;
    }
    return wallpaper_state_finish_transition(state, item_id);
}

static bool valid_six_digit_passkey(const char *passkey_text)
{
    if (passkey_text == NULL) {
        return false;
    }
    for (size_t index = 0U;
         index < APP_UI_WALLPAPER_PASSKEY_BYTES - 1U; ++index) {
        if (passkey_text[index] == '\0' ||
            !isdigit((unsigned char)passkey_text[index])) {
            return false;
        }
    }
    return passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES - 1U] == '\0';
}

static bool error_is_ui_local(uint16_t error_code)
{
    return error_code == APP_UI_WALLPAPER_ERROR_DELETE_FAILED ||
           error_code ==
               APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
}

static void set_radio_error(
    wallpaper_state_t *state, uint16_t error_code)
{
    if (!error_is_ui_local(state->error_code)) {
        state->error_code = error_code;
    }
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
    if (state == NULL || lifecycle > APP_UI_WALLPAPER_BLE_STOPPING ||
        status > APP_UI_WALLPAPER_BLE_STATUS_ERROR ||
        error_code > APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE ||
        rebind_state > APP_UI_WALLPAPER_REBIND_TERMINAL ||
        (shows_passkey &&
         (!valid_six_digit_passkey(passkey_text) ||
          rebind_seconds_remaining == 0U ||
          rebind_seconds_remaining > 30U))) {
        return false;
    }
    state->ble_lifecycle = lifecycle;
    state->ble_status = status;
    set_radio_error(state, error_code);
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    if (shows_passkey) {
        memcpy(state->passkey_text, passkey_text,
               APP_UI_WALLPAPER_PASSKEY_BYTES - 1U);
    }
    state->rebind_error_code =
        rebind_state == APP_UI_WALLPAPER_REBIND_TERMINAL
            ? rebind_error_code : 0U;
    state->rebind_state = rebind_state;
    state->rebind_seconds_remaining =
        shows_passkey ? rebind_seconds_remaining : 0U;
    return true;
}

bool wallpaper_state_set_transfer_status(
    wallpaper_state_t *state, uint32_t received_bytes,
    uint32_t total_bytes, uint16_t error_code)
{
    if (state == NULL ||
        error_code > APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE ||
        (total_bytes == 0U && received_bytes != 0U) ||
        received_bytes > total_bytes) {
        return false;
    }
    state->transfer_received_bytes = received_bytes;
    state->transfer_total_bytes = total_bytes;
    set_radio_error(state, error_code);
    state->ble_status = error_code != APP_UI_WALLPAPER_ERROR_NONE
        ? APP_UI_WALLPAPER_BLE_STATUS_ERROR
        : (total_bytes == 0U
               ? APP_UI_WALLPAPER_BLE_STATUS_READY
               : APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING);
    return true;
}

void wallpaper_state_clear_radio(wallpaper_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->ble_lifecycle = APP_UI_WALLPAPER_BLE_CLOSED;
    state->ble_status = APP_UI_WALLPAPER_BLE_STATUS_IDLE;
    set_radio_error(state, APP_UI_WALLPAPER_ERROR_NONE);
    state->transfer_received_bytes = 0U;
    state->transfer_total_bytes = 0U;
    memset(state->passkey_text, 0, sizeof(state->passkey_text));
    state->rebind_error_code = 0U;
    state->rebind_state = APP_UI_WALLPAPER_REBIND_IDLE;
    state->rebind_seconds_remaining = 0U;
}

void wallpaper_state_clear_transient(wallpaper_state_t *state)
{
    wallpaper_state_clear_radio(state);
    if (state == NULL) {
        return;
    }
    state->delete_visible_index = WALLPAPER_NO_VISIBLE_INDEX;
    state->delete_refresh_pending = false;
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
    if (state == NULL || !state->hold_active) {
        return false;
    }
    state->hold_elapsed_ms = elapsed_ms < WALLPAPER_HOLD_DURATION_MS
        ? elapsed_ms : WALLPAPER_HOLD_DURATION_MS;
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
