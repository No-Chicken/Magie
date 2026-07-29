#include "wallpaper_controller.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_image.h"
#include "lv_lib_pm.h"
#include "wallpaper_assets.h"
#include "wallpaper_view.h"

static lv_obj_t *s_face;
static app_ui_wallpaper_state_t s_state;
static wallpaper_carousel_buffers_t s_buffers;
static bool s_rendered;
static bool s_exit_dispatched;
static bool s_local_image_error;
static bool s_neighbor_failed;
static uint32_t s_state_sequence;

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

static const app_ui_wallpaper_item_t *resolve_item(
    uint32_t item_id)
{
    if (item_id == 0U) {
        return NULL;
    }
    const uint8_t item_count =
        s_state.item_count < APP_UI_WALLPAPER_PAGE_ITEMS
            ? s_state.item_count
            : APP_UI_WALLPAPER_PAGE_ITEMS;
    for (uint8_t index = 0U; index < item_count; ++index) {
        if (s_state.items[index].item_id == item_id &&
            s_state.items[index].available != 0U) {
            return &s_state.items[index];
        }
    }
    return NULL;
}

static const app_ui_wallpaper_item_t *resolve_visible_index(
    uint16_t visible_index)
{
    if (visible_index < s_state.page_offset) {
        return NULL;
    }
    const uint16_t relative =
        (uint16_t)(visible_index - s_state.page_offset);
    if (relative >= s_state.item_count ||
        relative >= APP_UI_WALLPAPER_PAGE_ITEMS ||
        s_state.items[relative].available == 0U) {
        return NULL;
    }
    return &s_state.items[relative];
}

static void release_slot(wallpaper_image_slot_t *slot)
{
    if (slot == NULL) {
        return;
    }
    if (slot->custom) {
        bsp_wallpaper_image_release(&slot->image);
    }
    memset(slot, 0, sizeof(*slot));
}

static void release_all_images(void)
{
    release_slot(&s_buffers.neighbor);
    release_slot(&s_buffers.current);
    s_buffers.neighbor_direction = 0;
}

static bool slot_matches(
    const wallpaper_image_slot_t *slot,
    const app_ui_wallpaper_item_t *item)
{
    if (slot == NULL || item == NULL || !slot->loaded ||
        slot->item_id != item->item_id ||
        slot->custom !=
            (item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM)) {
        return false;
    }
    return !slot->custom ||
           strncmp(
               slot->blob_key, item->blob_key,
               sizeof(slot->blob_key)) == 0;
}

static bool load_slot(
    wallpaper_image_slot_t *slot,
    const app_ui_wallpaper_item_t *item)
{
    if (slot == NULL || item == NULL ||
        item->available == 0U) {
        return false;
    }
    if (slot_matches(slot, item)) {
        return true;
    }
    release_slot(slot);
    slot->item_id = item->item_id;
    slot->custom =
        item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM;
    (void)snprintf(
        slot->name, sizeof(slot->name), "%s",
        item->name[0] == '\0' ? "Wallpaper" : item->name);
    if (!slot->custom) {
        slot->descriptor = &wallpaper_asset_eepaki;
        slot->loaded = true;
        return true;
    }
    if (bsp_wallpaper_image_load_rgb565(
            item->blob_key, &slot->image) != ESP_OK ||
        !bsp_wallpaper_image_is_loaded(&slot->image)) {
        release_slot(slot);
        return false;
    }
    slot->descriptor = &slot->image.descriptor;
    (void)snprintf(
        slot->blob_key, sizeof(slot->blob_key),
        "%s", item->blob_key);
    slot->loaded = true;
    return true;
}

static void promote_neighbor(void)
{
    release_slot(&s_buffers.current);
    s_buffers.current = s_buffers.neighbor;
    memset(&s_buffers.neighbor, 0, sizeof(s_buffers.neighbor));
    if (s_buffers.current.custom) {
        s_buffers.current.descriptor =
            &s_buffers.current.image.descriptor;
    }
    s_buffers.neighbor_direction = 0;
}

static void reconcile_images(void)
{
    s_local_image_error = false;
    s_neighbor_failed = false;
    if (s_state.total_count == 0U ||
        s_state.selected_item_id == 0U) {
        release_all_images();
        return;
    }

    if (s_state.transition_active != 0U) {
        if (!s_buffers.current.loaded) {
            const app_ui_wallpaper_item_t *current =
                resolve_item(s_state.selected_item_id);
            if (current != NULL &&
                !load_slot(&s_buffers.current, current)) {
                s_local_image_error = true;
            }
        }
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index(
                s_state.transition_target_visible_index);
        if (target != NULL &&
            target->item_id != s_buffers.current.item_id) {
            if (load_slot(&s_buffers.neighbor, target)) {
                s_buffers.neighbor_direction =
                    s_state.transition_direction;
            } else {
                s_neighbor_failed = true;
                s_local_image_error = true;
            }
        } else {
            release_slot(&s_buffers.neighbor);
            s_buffers.neighbor_direction = 0;
        }
        return;
    }

    if (s_buffers.neighbor.loaded &&
        s_buffers.neighbor.item_id ==
            s_state.selected_item_id) {
        promote_neighbor();
    } else {
        release_slot(&s_buffers.neighbor);
        s_buffers.neighbor_direction = 0;
    }
    const app_ui_wallpaper_item_t *current =
        resolve_item(s_state.selected_item_id);
    const bool retain_selected_current =
        current == NULL &&
        s_buffers.current.loaded &&
        s_buffers.current.item_id ==
            s_state.selected_item_id;
    if (!retain_selected_current &&
        !slot_matches(&s_buffers.current, current)) {
        release_slot(&s_buffers.current);
        if (current != NULL &&
            !load_slot(&s_buffers.current, current)) {
            s_local_image_error = true;
        }
    }
}

static uint8_t transfer_percent(
    const app_ui_wallpaper_state_t *state)
{
    if (state->transfer_total_bytes == 0U) {
        return 0U;
    }
    if (state->transfer_received_bytes >=
        state->transfer_total_bytes) {
        return 100U;
    }
    return (uint8_t)(
        ((uint64_t)state->transfer_received_bytes * 100U) /
        state->transfer_total_bytes);
}

static const char *error_text(uint16_t error_code)
{
    switch (error_code) {
        case APP_UI_WALLPAPER_ERROR_UNSUPPORTED_VERSION:
            return "Update EEPaki";
        case APP_UI_WALLPAPER_ERROR_NOT_OWNER:
            return "Owned by another phone";
        case APP_UI_WALLPAPER_ERROR_AUTH_REQUIRED:
            return "Pairing required";
        case APP_UI_WALLPAPER_ERROR_BUSY:
            return "Transfer busy";
        case APP_UI_WALLPAPER_ERROR_INVALID_FORMAT:
            return "Invalid image";
        case APP_UI_WALLPAPER_ERROR_INVALID_LENGTH:
            return "Invalid size";
        case APP_UI_WALLPAPER_ERROR_INVALID_OFFSET:
            return "Transfer out of order";
        case APP_UI_WALLPAPER_ERROR_CHUNK_CRC_MISMATCH:
            return "Chunk check failed";
        case APP_UI_WALLPAPER_ERROR_IMAGE_SHA_MISMATCH:
            return "Image check failed";
        case APP_UI_WALLPAPER_ERROR_FLASH_FULL:
            return "Storage full";
        case APP_UI_WALLPAPER_ERROR_FLASH_IO:
            return "Storage unavailable";
        case APP_UI_WALLPAPER_ERROR_TIMEOUT:
            return "Transfer timed out";
        case APP_UI_WALLPAPER_ERROR_TRANSFER_NOT_FOUND:
            return "Transfer not found";
        case APP_UI_WALLPAPER_ERROR_DELETE_FAILED:
            return "Delete failed";
        case APP_UI_WALLPAPER_ERROR_INTERNAL:
            return "Wallpaper unavailable";
        default:
            return "Try again";
    }
}

static bool six_digit_passkey(const char *passkey)
{
    if (passkey == NULL) {
        return false;
    }
    for (size_t index = 0U; index < 6U; ++index) {
        if (passkey[index] < '0' || passkey[index] > '9') {
            return false;
        }
    }
    return passkey[6] == '\0';
}

static void format_status(
    wallpaper_view_render_data_t *data)
{
    const char *status = "";
    const char *detail = "";
    data->transfer_percent = transfer_percent(&s_state);
    data->transfer_visible = false;
    data->status_visible = false;
    if (s_local_image_error) {
        status = "Error";
        detail = "Wallpaper unavailable";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
        APP_UI_WALLPAPER_BLE_STARTING) {
        status = "Starting";
        detail = "Preparing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_lifecycle ==
               APP_UI_WALLPAPER_BLE_STOPPING) {
        status = "Stopping";
        detail = "Closing Bluetooth";
        data->status_visible = true;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING) {
        status = "Pairing";
        data->status_visible = true;
        if (six_digit_passkey(s_state.passkey_text)) {
            (void)snprintf(
                data->detail, sizeof(data->detail),
                "Code %.6s", s_state.passkey_text);
            detail = data->detail;
        } else {
            detail = "Check EEPaki";
        }
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING) {
        status = "Transferring";
        data->status_visible = true;
        data->transfer_visible = true;
        (void)snprintf(
            data->detail, sizeof(data->detail),
            "Transfer %u%%", data->transfer_percent);
        detail = data->detail;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_ERROR) {
        status = "Error";
        detail = error_text(s_state.error_code);
        data->status_visible = true;
    }
    (void)snprintf(
        data->status, sizeof(data->status), "%s", status);
    if (detail != data->detail) {
        (void)snprintf(
            data->detail, sizeof(data->detail), "%s", detail);
    }
}

static bool delete_blocked(void)
{
    return s_state.delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           s_state.total_count == 0U ||
           s_state.selected_item_id == 0U;
}

static bool swipe_begin(int8_t direction, void *context)
{
    (void)context;
    if (s_state.transition_active != 0U ||
        s_state.delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
        return false;
    }
    if (s_state.delete_state !=
        APP_UI_WALLPAPER_DELETE_CLOSED) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            s_state.selected_item_id);
    }
    if (s_state.total_count <= 1U) {
        return false;
    }
    return post_command(
        direction > 0
            ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
            : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
        0U);
}

static void transition_complete(
    uint32_t item_id, void *context)
{
    (void)context;
    if (s_state.transition_active != 0U &&
        item_id != 0U) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_SELECT, item_id);
    }
}

static void transition_cancel(
    uint32_t item_id, void *context)
{
    (void)context;
    if (item_id != 0U) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_SELECT, item_id);
    }
}

static bool delete_reveal(void *context)
{
    (void)context;
    if (!delete_blocked() &&
        s_state.delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
            s_state.selected_item_id);
    }
    return false;
}

static void delete_tap(void *context)
{
    (void)context;
    if (delete_blocked()) {
        return;
    }
    if (s_state.delete_state ==
        APP_UI_WALLPAPER_DELETE_REVEALED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE_ARM,
            s_state.selected_item_id);
    } else if (
        s_state.delete_state ==
        APP_UI_WALLPAPER_DELETE_ARMED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE,
            s_state.selected_item_id);
    }
}

static bool delete_close(void *context)
{
    (void)context;
    if (s_state.delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING &&
        s_state.selected_item_id != 0U) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            s_state.selected_item_id);
    }
    return false;
}

static void hold_begin(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_BEGIN, 0U);
}

static void hold_release(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_RELEASE, 0U);
}

static void hold_cancel(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
}

static const wallpaper_view_callbacks_t s_callbacks = {
    .swipe_begin = swipe_begin,
    .transition_complete = transition_complete,
    .transition_cancel = transition_cancel,
    .delete_reveal = delete_reveal,
    .delete_tap = delete_tap,
    .delete_close = delete_close,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static void clean_view(void)
{
    wallpaper_view_stop();
    if (s_face != NULL && lv_obj_is_valid(s_face)) {
        lv_obj_clean(s_face);
    }
}

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    wallpaper_view_render_data_t data = {
        .current_image = s_buffers.current.descriptor,
        .neighbor_image = s_buffers.neighbor.descriptor,
        .current_item_id = s_buffers.current.item_id,
        .neighbor_item_id = s_buffers.neighbor.item_id,
        .state_sequence = s_state_sequence,
        .focused_index = s_state.focused_visible_index,
        .total_count = s_state.total_count,
        .neighbor_direction = s_buffers.neighbor_direction,
        .delete_state = s_state.delete_state,
        .empty = s_state.total_count == 0U,
        .delete_blocked = delete_blocked(),
        .transition_active =
            s_state.transition_active != 0U,
        .neighbor_failed = s_neighbor_failed,
    };
    (void)snprintf(
        data.title, sizeof(data.title), "%s",
        s_buffers.current.name[0] == '\0'
            ? "Wallpaper"
            : s_buffers.current.name);
    format_status(&data);
    s_rendered = wallpaper_view_render_carousel(
        s_face, &data, &s_callbacks);
    if (!s_rendered) {
        clean_view();
    }
    wallpaper_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
}

void wallpaper_controller_build(lv_obj_t *screen)
{
    if (screen == NULL) {
        return;
    }
    clean_view();
    release_all_images();
    memset(&s_state, 0, sizeof(s_state));
    s_state_sequence = 0U;
    s_exit_dispatched = false;
    s_local_image_error = false;
    s_neighbor_failed = false;
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_face = lv_obj_create(screen);
    if (s_face == NULL) {
        return;
    }
    lv_obj_set_size(s_face, 464, 464);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_face, true, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x0A1020), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
}

void wallpaper_controller_destroy(void)
{
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    post_command(APP_UI_CMD_CLOSE_APP, 0U);
    clean_view();
    release_all_images();
    s_face = NULL;
    s_rendered = false;
}

void wallpaper_controller_enter(void)
{
    post_command(APP_UI_CMD_OPEN_APP, 0U);
}

void wallpaper_controller_leave(void)
{
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    post_command(APP_UI_CMD_CLOSE_APP, 0U);
    clean_view();
    release_all_images();
    s_rendered = false;
}

void wallpaper_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL ||
        message->type != APP_UI_STATE_WALLPAPER) {
        return;
    }
    const app_ui_wallpaper_state_t next =
        message->payload.wallpaper;
    const bool sequence_changed =
        message->sequence != s_state_sequence;
    s_state_sequence = message->sequence;
    if (next.exit_requested != 0U || next.page == 0U) {
        if (!s_exit_dispatched &&
            pm_goto_direct("launcher") == ESP_OK) {
            clean_view();
            release_all_images();
            s_exit_dispatched = true;
        }
        return;
    }
    s_exit_dispatched = false;
    app_ui_wallpaper_state_t comparable_next = next;
    app_ui_wallpaper_state_t comparable_current = s_state;
    comparable_next.hold_active = 0U;
    comparable_next.hold_percent = 0U;
    comparable_current.hold_active = 0U;
    comparable_current.hold_percent = 0U;
    const bool content_changed = !s_rendered ||
        memcmp(
            &comparable_next, &comparable_current,
            sizeof(comparable_next)) != 0;
    s_state = next;
    const bool retry_missing_image =
        s_state.total_count != 0U &&
        !s_buffers.current.loaded;
    if (content_changed || retry_missing_image) {
        reconcile_images();
        render();
    } else if (sequence_changed) {
        render();
    } else {
        wallpaper_view_set_hold_progress(
            s_state.hold_active != 0U,
            s_state.hold_percent);
    }
}

bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return wallpaper_view_render_icon(parent);
}
