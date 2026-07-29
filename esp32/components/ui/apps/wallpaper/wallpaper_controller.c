#include "wallpaper_controller.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_image.h"
#include "lv_lib_pm.h"
#include "wallpaper_assets.h"
#include "wallpaper_view.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
static const char *TAG = "wallpaper_cache";
#define WALLPAPER_CACHE_LOG(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define WALLPAPER_CACHE_LOG(...) ((void)0)
#endif

static lv_obj_t *s_face;
static app_ui_wallpaper_state_t s_state;
static wallpaper_image_cache_t s_cache;
static uint32_t s_presented_neighbor_id;
static int8_t s_presented_neighbor_direction;
static bool s_rendered;
static bool s_exit_dispatched;
static bool s_local_image_error;
static uint32_t s_state_sequence;

static void render(void);
static void cache_warm_next(void *raw_generation);

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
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

static wallpaper_cache_entry_t *cache_find(uint32_t item_id)
{
    if (item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        if (s_cache.entries[index].item_id == item_id) {
            return &s_cache.entries[index];
        }
    }
    return NULL;
}

static const wallpaper_cache_entry_t *cache_find_ready(
    uint32_t item_id)
{
    const wallpaper_cache_entry_t *entry = cache_find(item_id);
    return entry != NULL &&
                   entry->state == WALLPAPER_CACHE_READY
               ? entry
               : NULL;
}

static bool cache_identity_matches(
    const wallpaper_cache_entry_t *entry,
    const app_ui_wallpaper_item_t *item)
{
    if (entry == NULL || item == NULL ||
        entry->item_id == 0U ||
        entry->item_id != item->item_id ||
        entry->custom !=
            (item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM)) {
        return false;
    }
    return !entry->custom ||
           strncmp(
               entry->blob_key, item->blob_key,
               sizeof(entry->blob_key)) == 0;
}

static void cache_release_entry(wallpaper_cache_entry_t *entry)
{
    if (entry == NULL) {
        return;
    }
    if (entry->custom &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        bsp_wallpaper_image_release(&entry->image);
    }
    memset(entry, 0, sizeof(*entry));
}

static void cache_release_all(void)
{
    const uint32_t generation = s_cache.generation;
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        cache_release_entry(&s_cache.entries[index]);
    }
    memset(&s_cache, 0, sizeof(s_cache));
    s_cache.generation = generation;
    s_presented_neighbor_id = 0U;
    s_presented_neighbor_direction = 0;
}

static bool cache_state_is_bounded(
    const app_ui_wallpaper_state_t *state)
{
    return state != NULL &&
           state->total_count <= APP_UI_WALLPAPER_PAGE_ITEMS &&
           state->page_offset == 0U &&
           state->item_count == state->total_count;
}

static const app_ui_wallpaper_item_t *cache_desired_item_at(
    const app_ui_wallpaper_state_t *state, uint8_t index)
{
    if (state == NULL || index >= state->item_count ||
        index >= APP_UI_WALLPAPER_PAGE_ITEMS) {
        return NULL;
    }
    const app_ui_wallpaper_item_t *item = &state->items[index];
    return item->item_id != 0U && item->available != 0U
               ? item
               : NULL;
}

static bool cache_reconcile_desired(
    const app_ui_wallpaper_state_t *state)
{
    const bool bounded = cache_state_is_bounded(state);
    const uint8_t desired_count =
        bounded ? state->item_count : 0U;
    uint32_t desired_ids[APP_UI_WALLPAPER_PAGE_ITEMS] = {0};
    bool identities_changed =
        s_cache.desired_count != desired_count;

    for (uint8_t index = 0U; index < desired_count; ++index) {
        const app_ui_wallpaper_item_t *item =
            cache_desired_item_at(state, index);
        desired_ids[index] = item != NULL ? item->item_id : 0U;
        if (s_cache.desired_item_ids[index] !=
            desired_ids[index]) {
            identities_changed = true;
        }
        wallpaper_cache_entry_t *entry =
            cache_find(desired_ids[index]);
        if (item == NULL ||
            !cache_identity_matches(entry, item)) {
            identities_changed = true;
        }
    }
    for (uint8_t index = desired_count;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        if (s_cache.desired_item_ids[index] != 0U) {
            identities_changed = true;
        }
    }

    if (!identities_changed) {
        s_local_image_error =
            !bounded || s_cache.any_failed;
        return false;
    }

    uint8_t retained = 0U;
    uint8_t removed = 0U;
    for (uint8_t entry_index = 0U;
         entry_index < APP_UI_WALLPAPER_PAGE_ITEMS;
         ++entry_index) {
        wallpaper_cache_entry_t *entry =
            &s_cache.entries[entry_index];
        if (entry->item_id == 0U) {
            continue;
        }
        bool keep = false;
        for (uint8_t item_index = 0U;
             item_index < desired_count; ++item_index) {
            const app_ui_wallpaper_item_t *item =
                cache_desired_item_at(state, item_index);
            if (cache_identity_matches(entry, item)) {
                keep = true;
                break;
            }
        }
        if (keep) {
            ++retained;
        } else {
            entry->state = WALLPAPER_CACHE_STALE;
            ++removed;
        }
    }

    memcpy(
        s_cache.desired_item_ids, desired_ids,
        sizeof(s_cache.desired_item_ids));
    s_cache.desired_count = desired_count;
    s_cache.warm_cursor = 0U;
    s_cache.warming = false;
    s_cache.any_failed = false;
    uint8_t added = 0U;
    for (uint8_t index = 0U; index < desired_count; ++index) {
        const app_ui_wallpaper_item_t *item =
            cache_desired_item_at(state, index);
        wallpaper_cache_entry_t *entry =
            cache_find(desired_ids[index]);
        if (item == NULL ||
            !cache_identity_matches(entry, item)) {
            s_cache.warming = true;
            ++added;
        } else if (entry->state == WALLPAPER_CACHE_EMPTY ||
                   entry->state == WALLPAPER_CACHE_LOADING) {
            s_cache.warming = true;
        } else if (
            entry->state == WALLPAPER_CACHE_FAILED) {
            s_cache.any_failed = true;
        }
    }
    s_local_image_error = !bounded;
    WALLPAPER_CACHE_LOG(
        "reconcile retained=%u added=%u removed=%u desired=%u",
        (unsigned)retained, (unsigned)added,
        (unsigned)removed, (unsigned)desired_count);
    return true;
}

static void cache_release_stale_after_render(void)
{
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        if (s_cache.entries[index].state ==
            WALLPAPER_CACHE_STALE) {
            cache_release_entry(&s_cache.entries[index]);
        }
    }
}

static bool cache_materialize_missing(
    const app_ui_wallpaper_state_t *state)
{
    if (!cache_state_is_bounded(state)) {
        s_cache.warming = false;
        s_local_image_error = true;
        return false;
    }
    bool success = true;
    for (uint8_t item_index = 0U;
         item_index < s_cache.desired_count; ++item_index) {
        const app_ui_wallpaper_item_t *item =
            cache_desired_item_at(state, item_index);
        if (item == NULL) {
            success = false;
            s_cache.any_failed = true;
            continue;
        }
        wallpaper_cache_entry_t *entry =
            cache_find(item->item_id);
        if (cache_identity_matches(entry, item)) {
            continue;
        }
        entry = NULL;
        for (uint8_t entry_index = 0U;
             entry_index < APP_UI_WALLPAPER_PAGE_ITEMS;
             ++entry_index) {
            if (s_cache.entries[entry_index].item_id == 0U) {
                entry = &s_cache.entries[entry_index];
                break;
            }
        }
        if (entry == NULL) {
            success = false;
            s_cache.any_failed = true;
            continue;
        }
        entry->item_id = item->item_id;
        entry->custom =
            item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM;
        (void)snprintf(
            entry->name, sizeof(entry->name), "%s",
            item->name[0] == '\0' ? "Wallpaper" : item->name);
        (void)snprintf(
            entry->blob_key, sizeof(entry->blob_key),
            "%s", item->blob_key);
        if (entry->custom) {
            entry->state = WALLPAPER_CACHE_EMPTY;
        } else {
            entry->descriptor = &wallpaper_asset_eepaki;
            entry->state = WALLPAPER_CACHE_READY;
        }
    }

    s_cache.warm_cursor = 0U;
    s_cache.warming = false;
    for (uint8_t index = 0U;
         index < s_cache.desired_count; ++index) {
        wallpaper_cache_entry_t *entry =
            cache_find(s_cache.desired_item_ids[index]);
        if (entry != NULL && entry->custom &&
            (entry->state == WALLPAPER_CACHE_EMPTY ||
             entry->state == WALLPAPER_CACHE_LOADING)) {
            s_cache.warming = true;
        }
    }
    if (!success) {
        s_local_image_error = true;
    }
    return success;
}

static bool cache_prepare_failed_retry(void)
{
    if (!s_cache.any_failed || s_cache.warming) {
        return false;
    }
    bool retrying = false;
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        wallpaper_cache_entry_t *entry =
            &s_cache.entries[index];
        if (entry->state == WALLPAPER_CACHE_FAILED) {
            entry->state = WALLPAPER_CACHE_EMPTY;
            retrying = true;
        }
    }
    if (!retrying) {
        return false;
    }
    s_cache.warm_cursor = 0U;
    s_cache.warming = true;
    s_cache.any_failed = false;
    s_local_image_error = false;
    return true;
}

#ifdef ESP_PLATFORM
static size_t cache_owned_custom_bytes(void)
{
    size_t total = 0U;
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        const wallpaper_cache_entry_t *entry =
            &s_cache.entries[index];
        if (entry->custom &&
            bsp_wallpaper_image_is_loaded(&entry->image)) {
            total += entry->image.bytes;
        }
    }
    return total;
}
#endif

static bool schedule_cache_warm(void)
{
    if (!s_cache.warming || s_cache.warm_scheduled) {
        return false;
    }
    void *token = (void *)(uintptr_t)s_cache.generation;
    if (lv_async_call(cache_warm_next, token) != LV_RESULT_OK) {
        return false;
    }
    s_cache.warm_scheduled = true;
    WALLPAPER_CACHE_LOG(
        "warm scheduled generation=%lu cursor=%u",
        (unsigned long)s_cache.generation,
        (unsigned)s_cache.warm_cursor);
    return true;
}

static void cancel_cache_warm(void)
{
    if (s_cache.warm_scheduled) {
        void *token = (void *)(uintptr_t)s_cache.generation;
        (void)lv_async_call_cancel(cache_warm_next, token);
    }
    s_cache.warm_scheduled = false;
}

static void cache_finish_warm(void)
{
    s_cache.warming = false;
    s_local_image_error = s_cache.any_failed;
    WALLPAPER_CACHE_LOG(
        "warm end generation=%lu failed=%u owned_bytes=%u",
        (unsigned long)s_cache.generation,
        s_cache.any_failed ? 1U : 0U,
        (unsigned)cache_owned_custom_bytes());
    render();
    cache_release_stale_after_render();
}

static void cache_fail_unscheduled_entries(void)
{
    for (uint8_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS; ++index) {
        wallpaper_cache_entry_t *entry =
            &s_cache.entries[index];
        if (entry->custom &&
            entry->state == WALLPAPER_CACHE_EMPTY) {
            entry->state = WALLPAPER_CACHE_FAILED;
        }
    }
    s_cache.any_failed = true;
    cache_finish_warm();
}

static void cache_warm_next(void *raw_generation)
{
    const uint32_t generation =
        (uint32_t)(uintptr_t)raw_generation;
    if (generation != s_cache.generation) {
        return;
    }
    s_cache.warm_scheduled = false;
    if (s_face == NULL || !lv_obj_is_valid(s_face) ||
        !s_cache.warming) {
        return;
    }

    wallpaper_cache_entry_t *entry = NULL;
    while (s_cache.warm_cursor < s_cache.desired_count) {
        const uint32_t item_id =
            s_cache.desired_item_ids[s_cache.warm_cursor++];
        wallpaper_cache_entry_t *candidate =
            cache_find(item_id);
        if (candidate != NULL && candidate->custom &&
            candidate->state == WALLPAPER_CACHE_EMPTY) {
            entry = candidate;
            break;
        }
    }
    if (entry == NULL) {
        cache_finish_warm();
        return;
    }

    entry->state = WALLPAPER_CACHE_LOADING;
#ifdef ESP_PLATFORM
    const int64_t started_us = esp_timer_get_time();
#endif
    WALLPAPER_CACHE_LOG(
        "warm start item=%lu key=%s",
        (unsigned long)entry->item_id, entry->blob_key);
    const esp_err_t result =
        bsp_wallpaper_image_load_rgb565(
            entry->blob_key, &entry->image);
    if (result == ESP_OK &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        entry->descriptor = &entry->image.descriptor;
        entry->state = WALLPAPER_CACHE_READY;
    } else {
        bsp_wallpaper_image_release(&entry->image);
        entry->descriptor = NULL;
        entry->state = WALLPAPER_CACHE_FAILED;
        s_cache.any_failed = true;
    }
#ifdef ESP_PLATFORM
    const int64_t elapsed_us =
        esp_timer_get_time() - started_us;
    WALLPAPER_CACHE_LOG(
        "warm item=%lu key=%s elapsed_us=%lld result=%s "
        "owned_bytes=%u",
        (unsigned long)entry->item_id, entry->blob_key,
        (long long)elapsed_us,
        entry->state == WALLPAPER_CACHE_READY
            ? "ready" : "failed",
        (unsigned)cache_owned_custom_bytes());
#endif

    bool pending = false;
    for (uint8_t cursor = s_cache.warm_cursor;
         cursor < s_cache.desired_count; ++cursor) {
        const wallpaper_cache_entry_t *candidate =
            cache_find(
                s_cache.desired_item_ids[cursor]);
        if (candidate != NULL && candidate->custom &&
            candidate->state == WALLPAPER_CACHE_EMPTY) {
            pending = true;
            break;
        }
    }
    if (pending) {
        if (!schedule_cache_warm()) {
            cache_fail_unscheduled_entries();
        }
    } else {
        cache_finish_warm();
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
    if (s_state.ble_lifecycle ==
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
    } else if (s_cache.warming) {
        status = "Loading wallpapers";
        detail = "Preparing images";
        data->status_visible = true;
    } else if (s_local_image_error) {
        status = "Error";
        detail = "Wallpaper unavailable";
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
    const wallpaper_cache_entry_t *current =
        cache_find_ready(s_state.selected_item_id);
    const wallpaper_cache_entry_t *current_metadata =
        cache_find(s_state.selected_item_id);
    const wallpaper_cache_entry_t *neighbor = NULL;
    bool neighbor_failed = false;
    s_presented_neighbor_id = 0U;
    s_presented_neighbor_direction = 0;
    if (s_state.transition_active != 0U) {
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index(
                s_state.transition_target_visible_index);
        if (target != NULL) {
            const wallpaper_cache_entry_t *target_entry =
                cache_find(target->item_id);
            if (target_entry != NULL &&
                target_entry->state == WALLPAPER_CACHE_READY) {
                neighbor = target_entry;
                s_presented_neighbor_id = target_entry->item_id;
                s_presented_neighbor_direction =
                    s_state.transition_direction;
            } else if (
                target_entry != NULL &&
                target_entry->state ==
                    WALLPAPER_CACHE_FAILED) {
                neighbor_failed = true;
            }
        }
    }
    wallpaper_view_render_data_t data = {
        .current_image =
            current != NULL ? current->descriptor : NULL,
        .neighbor_image =
            neighbor != NULL ? neighbor->descriptor : NULL,
        .current_item_id =
            current != NULL ? current->item_id : 0U,
        .neighbor_item_id = s_presented_neighbor_id,
        .state_sequence = s_state_sequence,
        .focused_index = s_state.focused_visible_index,
        .total_count = s_state.total_count,
        .neighbor_direction = s_presented_neighbor_direction,
        .delete_state = s_state.delete_state,
        .empty = s_state.total_count == 0U,
        .delete_blocked = delete_blocked(),
        .transition_active =
            s_state.transition_active != 0U,
        .neighbor_failed = neighbor_failed,
        .cache_loading = s_cache.warming,
        .input_enabled =
            !s_cache.warming &&
            (s_state.total_count == 0U ||
             cache_find_ready(
                 s_state.selected_item_id) != NULL),
    };
    (void)snprintf(
        data.title, sizeof(data.title), "%s",
        current_metadata == NULL ||
                current_metadata->name[0] == '\0'
            ? "Wallpaper"
            : current_metadata->name);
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
    cancel_cache_warm();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
    memset(&s_state, 0, sizeof(s_state));
    s_cache.generation = 1U;
    s_state_sequence = 0U;
    s_exit_dispatched = false;
    s_local_image_error = false;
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
    cancel_cache_warm();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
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
    cancel_cache_warm();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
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
            cancel_cache_warm();
            clean_view();
            ++s_cache.generation;
            cache_release_all();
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
    const bool retry_failed =
        !content_changed &&
        !s_cache.warming && s_cache.any_failed;
    if (content_changed || retry_failed) {
        bool cache_changed =
            cache_reconcile_desired(&s_state);
        if (!cache_changed && retry_failed) {
            cache_changed = cache_prepare_failed_retry();
        }
        if (cache_changed) {
            cancel_cache_warm();
            ++s_cache.generation;
            render();
            cache_release_stale_after_render();
            (void)cache_materialize_missing(&s_state);
            render();
            if (s_cache.warming) {
                if (!schedule_cache_warm()) {
                    cache_fail_unscheduled_entries();
                }
            }
        } else {
            render();
        }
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
