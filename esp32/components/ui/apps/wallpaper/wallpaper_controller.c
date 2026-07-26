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
static bsp_wallpaper_image_t s_custom_image;
static uint32_t s_custom_item_id;
static uint16_t s_hidden_builtin_count;
static char s_custom_blob_key[APP_UI_WALLPAPER_BLOB_KEY_BYTES];
static bool s_rendered;
static bool s_exit_dispatched;

static void post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_select.item_id = item_id;
    (void)app_ui_command_post(&command);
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
    for (uint8_t item_index = 0U;
         item_index < item_count; ++item_index) {
        if (s_state.items[item_index].item_id == item_id &&
            s_state.items[item_index].available != 0U) {
            return &s_state.items[item_index];
        }
    }
    return NULL;
}

static void select(uint32_t item_id, void *context)
{
    (void)context;
    if (resolve_item(item_id) != NULL) {
        post_command(APP_UI_CMD_WALLPAPER_SELECT, item_id);
    }
}

static void gesture(ui_gesture_t direction, void *context)
{
    (void)context;
    if (direction == UI_GESTURE_LEFT) {
        post_command(APP_UI_CMD_WALLPAPER_NEXT_PAGE, 0U);
    } else if (direction == UI_GESTURE_RIGHT) {
        post_command(APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE, 0U);
    }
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
    .select = select,
    .gesture = gesture,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static void release_custom_image(void)
{
    bsp_wallpaper_image_release(&s_custom_image);
    s_custom_item_id = 0U;
    memset(s_custom_blob_key, 0, sizeof(s_custom_blob_key));
}

static bool same_custom_image(
    const app_ui_wallpaper_item_t *item)
{
    return item != NULL && s_custom_image.pixels != NULL &&
           s_custom_item_id == item->item_id &&
           strncmp(
               s_custom_blob_key, item->blob_key,
               sizeof(s_custom_blob_key)) == 0;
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
    const char *status = "Offline";
    const char *detail = "Open EEPaki to add";
    data->transfer_percent = transfer_percent(&s_state);
    data->transfer_visible = false;

    if (s_state.ble_lifecycle ==
        APP_UI_WALLPAPER_BLE_STARTING) {
        status = "Starting";
        detail = "Preparing Bluetooth";
    } else if (s_state.ble_lifecycle ==
               APP_UI_WALLPAPER_BLE_STOPPING) {
        status = "Stopping";
        detail = "Closing Bluetooth";
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING) {
        status = "Advertising";
        detail = "Open EEPaki to add";
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING) {
        status = "Pairing";
        if (six_digit_passkey(s_state.passkey_text)) {
            (void)snprintf(
                data->detail, sizeof(data->detail),
                "Code %.6s", s_state.passkey_text);
            detail = data->detail;
        } else {
            detail = "Check EEPaki";
        }
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_READY) {
        status = "Ready";
        detail = "Choose a wallpaper";
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING) {
        status = "Transferring";
        data->transfer_visible = true;
        (void)snprintf(
            data->detail, sizeof(data->detail),
            "Transfer %u%%", data->transfer_percent);
        detail = data->detail;
    } else if (s_state.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_ERROR) {
        status = "Error";
        detail = error_text(s_state.error_code);
    }

    (void)snprintf(
        data->status, sizeof(data->status), "%s", status);
    if (detail != data->detail) {
        (void)snprintf(
            data->detail, sizeof(data->detail), "%s", detail);
    }
}

static void copy_item(
    wallpaper_view_item_t *target,
    const app_ui_wallpaper_item_t *source)
{
    memset(target, 0, sizeof(*target));
    target->item_id = source->item_id;
    target->enabled = source->available != 0U;
    target->image =
        source->kind == APP_UI_WALLPAPER_ITEM_BUILT_IN
            ? &wallpaper_asset_eepaki
            : NULL;
    (void)snprintf(
        target->title, sizeof(target->title), "%s",
        source->name[0] == '\0' ? "Wallpaper" : source->name);
}

static void add_placeholder(
    wallpaper_view_render_data_t *data)
{
    if (data->item_count >= WALLPAPER_VIEW_ITEM_COUNT) {
        return;
    }
    wallpaper_view_item_t *item =
        &data->items[data->item_count++];
    memset(item, 0, sizeof(*item));
    item->placeholder = true;
    (void)snprintf(
        item->title, sizeof(item->title),
        "%s", "Add from EEPaki");
}

static void update_hidden_builtins(void)
{
    if (s_state.page_offset != 0U) {
        return;
    }
    uint16_t builtins = 0U;
    const uint8_t count =
        s_state.item_count < APP_UI_WALLPAPER_PAGE_ITEMS
            ? s_state.item_count
            : APP_UI_WALLPAPER_PAGE_ITEMS;
    for (uint8_t index = 0U; index < count; ++index) {
        if (s_state.items[index].kind ==
            APP_UI_WALLPAPER_ITEM_BUILT_IN) {
            ++builtins;
        }
    }
    s_hidden_builtin_count =
        builtins > 0U ? (uint16_t)(builtins - 1U) : 0U;
}

static void build_gallery_data(
    wallpaper_view_render_data_t *data)
{
    update_hidden_builtins();
    bool builtin_added = false;
    const uint8_t count =
        s_state.item_count < APP_UI_WALLPAPER_PAGE_ITEMS
            ? s_state.item_count
            : APP_UI_WALLPAPER_PAGE_ITEMS;
    for (uint8_t index = 0U;
         index < count &&
         data->item_count < WALLPAPER_VIEW_ITEM_COUNT;
         ++index) {
        const app_ui_wallpaper_item_t *item =
            &s_state.items[index];
        if (item->kind == APP_UI_WALLPAPER_ITEM_BUILT_IN) {
            if (s_state.page_offset != 0U || builtin_added) {
                continue;
            }
            builtin_added = true;
        }
        copy_item(&data->items[data->item_count++], item);
    }

    const uint32_t logical_offset =
        s_state.page_offset > s_hidden_builtin_count
            ? (uint32_t)s_state.page_offset -
                  s_hidden_builtin_count
            : 0U;
    const uint32_t total_slots =
        1U + (uint32_t)s_state.custom_capacity;
    uint32_t visible_slots =
        logical_offset < total_slots
            ? total_slots - logical_offset
            : 0U;
    if (visible_slots > WALLPAPER_VIEW_ITEM_COUNT) {
        visible_slots = WALLPAPER_VIEW_ITEM_COUNT;
    }
    while (data->item_count < visible_slots) {
        add_placeholder(data);
    }
}

static bool prepare_fullscreen(
    wallpaper_view_render_data_t *data)
{
    const app_ui_wallpaper_item_t *item =
        resolve_item(s_state.selected_item_id);
    if (item == NULL) {
        release_custom_image();
        return false;
    }
    (void)snprintf(
        data->fullscreen_title,
        sizeof(data->fullscreen_title), "%s",
        item->name[0] == '\0' ? "Wallpaper" : item->name);
    if (item->kind == APP_UI_WALLPAPER_ITEM_BUILT_IN) {
        release_custom_image();
        data->fullscreen_image = &wallpaper_asset_eepaki;
        data->fullscreen_available = true;
        return true;
    }
    if (!same_custom_image(item)) {
        release_custom_image();
        const esp_err_t error =
            bsp_wallpaper_image_load_rgb565(
                item->blob_key, &s_custom_image);
        if (error != ESP_OK) {
            release_custom_image();
            return false;
        }
        s_custom_item_id = item->item_id;
        (void)snprintf(
            s_custom_blob_key, sizeof(s_custom_blob_key),
            "%s", item->blob_key);
    }
    data->fullscreen_image = &s_custom_image.descriptor;
    data->fullscreen_available = true;
    return true;
}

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
    clean_view();
    wallpaper_view_render_data_t data = {0};
    format_status(&data);
    bool rendered = false;
    if (s_state.page == 2U) {
        (void)prepare_fullscreen(&data);
        rendered = wallpaper_view_render_fullscreen(
            s_face, &data, &s_callbacks);
    } else {
        release_custom_image();
        build_gallery_data(&data);
        rendered = wallpaper_view_render_gallery(
            s_face, &data, &s_callbacks);
    }
    if (!rendered) {
        clean_view();
    }
    wallpaper_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
    s_rendered = rendered;
}

void wallpaper_controller_build(lv_obj_t *screen)
{
    if (screen == NULL) {
        return;
    }
    clean_view();
    release_custom_image();
    memset(&s_state, 0, sizeof(s_state));
    s_hidden_builtin_count = 0U;
    s_exit_dispatched = false;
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
    release_custom_image();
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
    release_custom_image();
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
    if (next.exit_requested != 0U || next.page == 0U) {
        clean_view();
        release_custom_image();
        if (!s_exit_dispatched) {
            s_exit_dispatched = true;
            (void)pm_goto_direct("launcher");
        }
        return;
    }
    s_exit_dispatched = false;
    const bool content_changed =
        !s_rendered ||
        next.page != s_state.page ||
        next.selected_item_id != s_state.selected_item_id ||
        next.total_count != s_state.total_count ||
        next.custom_capacity != s_state.custom_capacity ||
        next.page_offset != s_state.page_offset ||
        next.item_count != s_state.item_count ||
        next.ble_lifecycle != s_state.ble_lifecycle ||
        next.ble_status != s_state.ble_status ||
        next.error_code != s_state.error_code ||
        next.transfer_received_bytes !=
            s_state.transfer_received_bytes ||
        next.transfer_total_bytes !=
            s_state.transfer_total_bytes ||
        memcmp(
            next.passkey_text, s_state.passkey_text,
            sizeof(next.passkey_text)) != 0 ||
        memcmp(
            next.items, s_state.items,
            sizeof(next.items)) != 0;
    s_state = next;
    if (content_changed) {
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
