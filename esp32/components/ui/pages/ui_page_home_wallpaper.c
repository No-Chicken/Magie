#include "ui_page_home_wallpaper.h"
#include "ui_metrics.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_animation.h"
#include "bsp_wallpaper_image.h"
#include "lv_lib_animation.h"
#include "wallpaper_asset_registry.h"

#define HOME_WALLPAPER_SLOT_COUNT 3U
#define HOME_WALLPAPER_SLIDE_MS 250U
#define HOME_WALLPAPER_LOAD_DELAY_MS 20U
#define HOME_WALLPAPER_FRAME_DELAY_MS 16U
#define HOME_WALLPAPER_RETIRE_DELAY_MS 20U
#define HOME_WALLPAPER_COMMAND_RETRY_DELAY_MS 20U
#define HOME_WALLPAPER_SELECT_ACK_TIMEOUT_MS 1000U
#define HOME_WALLPAPER_MAX_OUTSTANDING_FRAMES 3U

typedef enum {
    HOME_CACHE_EMPTY = 0,
    HOME_CACHE_LOADING,
    HOME_CACHE_READY,
    HOME_CACHE_FAILED,
    HOME_CACHE_STALE,
} home_cache_state_t;

typedef struct {
    bsp_wallpaper_image_t image;
    const lv_image_dsc_t *descriptor;
    app_ui_wallpaper_item_t item;
    home_cache_state_t state;
    bool owned;
} home_cache_entry_t;

typedef struct {
    uint8_t slot;
    uint32_t sequence;
    lv_obj_t *owner;
    bool valid;
} home_frame_token_t;

static app_ui_wallpaper_state_t s_state;
static home_cache_entry_t s_cache[HOME_WALLPAPER_SLOT_COUNT];
static uint32_t s_desired_ids[HOME_WALLPAPER_SLOT_COUNT];
static uint8_t s_desired_count;
static uint32_t s_cache_generation;
static uint32_t s_state_sequence;
static bool s_state_seen;
static lv_obj_t *s_current_image;
static lv_obj_t *s_incoming_image;
static lv_timer_t *s_load_timer;
static lv_timer_t *s_select_ack_timer;
static lv_timer_t *s_command_retry_timer;
static uint32_t s_load_generation;
static bool s_sliding;
static bool s_obscured;
static bool s_sheet_obscured;
static bool s_rebind_obscured;
static bool s_leaving;
static uint32_t s_presented_item_id;
static uint32_t s_pending_item_id;
static int8_t s_pending_direction;

static bsp_wallpaper_animation_player_t *s_player;
static lv_timer_t *s_preview_timer;
static lv_timer_t *s_preview_retire_timer;
static uint32_t s_preview_generation;
static uint32_t s_preview_item_id;
static uint32_t s_preview_request_sequence;
static uint32_t s_playback_sequence;
static uint32_t s_pending_playback_stop_item_id;
static uint32_t s_pending_playback_stop_sequence;
static bool s_pending_select_cancel;
static bool s_select_cancel_waiting_ack;
static home_frame_token_t s_current_frame;
static home_frame_token_t
    s_retired_frames[HOME_WALLPAPER_MAX_OUTSTANDING_FRAMES];
static bool s_player_stopped;

static void maybe_start_preview(void);
static void populate_missing_desired(void);
static bool post_command(
    app_ui_command_type_t type, uint32_t item_id, uint32_t sequence);
static void rollback_pending_selection(void);
static void command_retry_timer_cb(lv_timer_t *timer);

static bool command_retry_pending(void)
{
    return s_pending_select_cancel || s_select_cancel_waiting_ack ||
           s_pending_playback_stop_item_id != 0U;
}

static bool command_retry_outbox_pending(void)
{
    return s_pending_select_cancel ||
           s_pending_playback_stop_item_id != 0U;
}

static void cancel_command_retry_timer(void)
{
    if (s_command_retry_timer != NULL) {
        lv_timer_del(s_command_retry_timer);
        s_command_retry_timer = NULL;
    }
}

static bool ensure_command_retry_timer(void)
{
    if (!command_retry_outbox_pending()) {
        cancel_command_retry_timer();
        return true;
    }
    if (s_command_retry_timer == NULL) {
        s_command_retry_timer = lv_timer_create(
            command_retry_timer_cb,
            HOME_WALLPAPER_COMMAND_RETRY_DELAY_MS, NULL);
    }
    return s_command_retry_timer != NULL;
}

static void complete_selection_rollback(void)
{
    s_pending_select_cancel = false;
    s_select_cancel_waiting_ack = true;
    rollback_pending_selection();
    (void)ensure_command_retry_timer();
}

static bool retry_select_cancel(void)
{
    if (!s_pending_select_cancel) {
        return true;
    }
    const uint32_t selected = s_state.carousel.selected_item_id;
    if (selected == 0U || !post_command(
            APP_UI_CMD_WALLPAPER_SELECT, selected, 0U)) {
        return false;
    }
    s_pending_select_cancel = false;
    s_select_cancel_waiting_ack = true;
    return true;
}

static bool retry_playback_stop(void)
{
    if (s_pending_playback_stop_item_id == 0U) {
        return true;
    }
    if (!post_command(
            APP_UI_CMD_WALLPAPER_PLAYBACK_STOP,
            s_pending_playback_stop_item_id,
            s_pending_playback_stop_sequence)) {
        return false;
    }
    s_pending_playback_stop_item_id = 0U;
    s_pending_playback_stop_sequence = 0U;
    return true;
}

static void command_retry_timer_cb(lv_timer_t *timer)
{
    if (timer != s_command_retry_timer) {
        return;
    }
    (void)retry_playback_stop();
    if (retry_select_cancel() && !s_pending_select_cancel &&
        s_pending_item_id != 0U) {
        complete_selection_rollback();
    }
    if (!command_retry_outbox_pending()) {
        cancel_command_retry_timer();
    }
    if (!command_retry_pending()) {
        maybe_start_preview();
    }
}

static void cancel_select_ack_timer(void)
{
    if (s_select_ack_timer != NULL) {
        lv_timer_del(s_select_ack_timer);
        s_select_ack_timer = NULL;
    }
}

static void rollback_pending_selection(void)
{
    if (s_current_image != NULL) {
        lv_obj_set_x(s_current_image, 0);
    }
    if (s_incoming_image != NULL) {
        lv_obj_set_x(
            s_incoming_image,
            s_pending_direction * ui_metrics_width());
    }
    s_pending_item_id = 0U;
    s_pending_direction = 0;
    maybe_start_preview();
}

static void select_ack_timeout_cb(lv_timer_t *timer)
{
    if (timer != s_select_ack_timer) {
        return;
    }
    s_select_ack_timer = NULL;
    lv_timer_del(timer);
    /* SELECT may be lost after NEXT/PREV activated the authoritative
     * transition. Selecting the still-current item is its typed cancel. */
    s_pending_select_cancel = true;
    if (retry_select_cancel()) {
        complete_selection_rollback();
    } else {
        (void)ensure_command_retry_timer();
    }
}

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id, uint32_t sequence)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.sequence = sequence;
    command.payload.wallpaper_select.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

static const app_ui_wallpaper_slot_t *slot_at(
    const app_ui_wallpaper_state_t *state, uint8_t index)
{
    if (state == NULL) {
        return NULL;
    }
    if (index == 0U) {
        return &state->carousel.current;
    }
    if (index == 1U) {
        return &state->carousel.previous;
    }
    return index == 2U ? &state->carousel.next : NULL;
}

static bool item_identity_equal(
    const app_ui_wallpaper_item_t *left,
    const app_ui_wallpaper_item_t *right)
{
    return left != NULL && right != NULL &&
           left->item_id == right->item_id &&
           left->kind == right->kind &&
           left->media_kind == right->media_kind &&
           strncmp(left->blob_key, right->blob_key,
                   sizeof(left->blob_key)) == 0;
}

static home_cache_entry_t *cache_find(uint32_t item_id)
{
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        if (s_cache[index].item.item_id == item_id) {
            return &s_cache[index];
        }
    }
    return NULL;
}

static void cache_release(home_cache_entry_t *entry)
{
    if (entry == NULL) {
        return;
    }
    if (entry->owned &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        bsp_wallpaper_image_release(&entry->image);
    }
    memset(entry, 0, sizeof(*entry));
}

static void cache_release_all(void)
{
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        cache_release(&s_cache[index]);
    }
    memset(s_desired_ids, 0, sizeof(s_desired_ids));
    s_desired_count = 0U;
}

static bool desired_contains(uint32_t item_id)
{
    for (uint8_t index = 0U; index < s_desired_count; ++index) {
        if (s_desired_ids[index] == item_id) {
            return true;
        }
    }
    return false;
}

static const app_ui_wallpaper_item_t *desired_item(uint8_t desired_index)
{
    if (desired_index >= s_desired_count) {
        return NULL;
    }
    const uint32_t item_id = s_desired_ids[desired_index];
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        const app_ui_wallpaper_slot_t *slot = slot_at(&s_state, index);
        if (slot != NULL && slot->valid != 0U &&
            slot->item.item_id == item_id) {
            return &slot->item;
        }
    }
    return NULL;
}

static void release_frame(home_frame_token_t *token)
{
    if (token->valid && s_player != NULL) {
        bsp_wallpaper_animation_release_frame(
            s_player, token->slot, token->sequence);
    }
    memset(token, 0, sizeof(*token));
}

static uint8_t retired_frame_count(void)
{
    uint8_t count = 0U;
    for (uint8_t index = 0U;
         index < HOME_WALLPAPER_MAX_OUTSTANDING_FRAMES; ++index) {
        count += s_retired_frames[index].valid ? 1U : 0U;
    }
    return count;
}

static bool retire_frame(home_frame_token_t *token)
{
    if (token == NULL || !token->valid) {
        return true;
    }
    for (uint8_t index = 0U;
         index < HOME_WALLPAPER_MAX_OUTSTANDING_FRAMES; ++index) {
        if (!s_retired_frames[index].valid) {
            s_retired_frames[index] = *token;
            memset(token, 0, sizeof(*token));
            return true;
        }
    }
    return false;
}

static void release_retired_frames_for(lv_obj_t *owner)
{
    for (uint8_t index = 0U;
         index < HOME_WALLPAPER_MAX_OUTSTANDING_FRAMES; ++index) {
        if (s_retired_frames[index].valid &&
            s_retired_frames[index].owner == owner) {
            release_frame(&s_retired_frames[index]);
        }
    }
}

static void destroy_player_if_stopped(void)
{
    if (s_player == NULL || s_current_frame.valid ||
        retired_frame_count() != 0U) {
        return;
    }
    if (!s_player_stopped) {
        s_player_stopped =
            bsp_wallpaper_animation_take_stopped(s_player, NULL);
    }
    if (s_player_stopped) {
        bsp_wallpaper_animation_destroy(s_player);
        s_player = NULL;
        s_player_stopped = false;
    }
}

static void cancel_preview_retire_timer(void)
{
    if (s_preview_retire_timer != NULL) {
        lv_timer_del(s_preview_retire_timer);
        s_preview_retire_timer = NULL;
    }
}

static void preview_retire_timer_cb(lv_timer_t *timer)
{
    if (timer != s_preview_retire_timer) {
        return;
    }
    destroy_player_if_stopped();
    if (s_player == NULL) {
        s_preview_retire_timer = NULL;
        lv_timer_del(timer);
        maybe_start_preview();
    }
}

static void preview_stop(void)
{
    if (s_preview_timer != NULL) {
        lv_timer_del(s_preview_timer);
        s_preview_timer = NULL;
    }
    ++s_preview_generation;
    if (s_preview_generation == 0U) {
        ++s_preview_generation;
    }
    if (s_player != NULL) {
        bsp_wallpaper_animation_request_stop(s_player);
    }
    if (s_preview_item_id != 0U) {
        s_pending_playback_stop_item_id = s_preview_item_id;
        s_pending_playback_stop_sequence = s_preview_request_sequence;
        (void)retry_playback_stop();
        (void)ensure_command_retry_timer();
    }
    /* Frame descriptors are player-owned. Restore the durable cover before
     * asynchronous token retirement is allowed to destroy the player. */
    home_cache_entry_t *cover = cache_find(s_presented_item_id);
    if (s_current_image != NULL && cover != NULL &&
        cover->state == HOME_CACHE_READY &&
        cover->descriptor != NULL) {
        lv_image_set_src(s_current_image, cover->descriptor);
    }
    (void)retire_frame(&s_current_frame);
    s_preview_item_id = 0U;
    s_preview_request_sequence = 0U;
    destroy_player_if_stopped();
    if (s_player == NULL) {
        cancel_preview_retire_timer();
    } else if (s_preview_retire_timer == NULL) {
        s_preview_retire_timer = lv_timer_create(
            preview_retire_timer_cb,
            HOME_WALLPAPER_RETIRE_DELAY_MS, NULL);
    }
}

static void update_obscured(void)
{
    const bool obscured =
        s_sheet_obscured || s_rebind_obscured || s_leaving;
    if (s_obscured == obscured) {
        return;
    }
    s_obscured = obscured;
    if (obscured) {
        preview_stop();
    } else {
        maybe_start_preview();
    }
}

static void image_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *owner = lv_event_get_target(event);
    if (code == LV_EVENT_DRAW_POST) {
        release_retired_frames_for(owner);
        destroy_player_if_stopped();
    } else if (code == LV_EVENT_DELETE) {
        release_retired_frames_for(owner);
        if (s_current_frame.valid &&
            s_current_frame.owner == owner) {
            release_frame(&s_current_frame);
        }
        destroy_player_if_stopped();
    }
    if (s_player == NULL) {
        cancel_preview_retire_timer();
    }
}

static void preview_timer_cb(lv_timer_t *timer)
{
    if (timer != s_preview_timer || s_player == NULL ||
        s_preview_item_id == 0U) {
        return;
    }
    static uint64_t now_us;
    now_us += UINT64_C(16000);
    bsp_wallpaper_animation_frame_t frame = {0};
    if (!bsp_wallpaper_animation_poll_frame(
            s_player, now_us, &frame)) {
        bsp_wallpaper_animation_diagnostics_t diagnostics = {0};
        if (bsp_wallpaper_animation_take_stopped(
                s_player, &diagnostics)) {
            s_player_stopped = true;
            preview_stop();
            home_cache_entry_t *cover =
                cache_find(s_presented_item_id);
            if (s_current_image != NULL && cover != NULL &&
                cover->state == HOME_CACHE_READY &&
                cover->descriptor != NULL) {
                lv_image_set_src(
                    s_current_image, cover->descriptor);
            }
            destroy_player_if_stopped();
        }
        return;
    }
    if (frame.generation != s_preview_generation ||
        frame.descriptor == NULL ||
        (s_current_frame.valid && retired_frame_count() >= 2U)) {
        bsp_wallpaper_animation_release_frame(
            s_player, frame.slot, frame.sequence);
        return;
    }
    if (!retire_frame(&s_current_frame)) {
        bsp_wallpaper_animation_release_frame(
            s_player, frame.slot, frame.sequence);
        return;
    }
    s_current_frame = (home_frame_token_t){
        .slot = frame.slot,
        .sequence = frame.sequence,
        .owner = s_current_image,
        .valid = true,
    };
    if (s_current_image != NULL) {
        lv_image_set_src(s_current_image, frame.descriptor);
    }
}

static void maybe_start_preview(void)
{
    const app_ui_wallpaper_item_t *current =
        &s_state.carousel.current.item;
    if (command_retry_pending() || s_obscured || s_sliding ||
        s_pending_item_id != 0U ||
        s_state.carousel.current.valid == 0U ||
        current->item_id != s_state.carousel.selected_item_id ||
        current->item_id != s_presented_item_id ||
        current->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        preview_stop();
        return;
    }
    if (s_preview_item_id != current->item_id) {
        preview_stop();
        ++s_playback_sequence;
        if (s_playback_sequence == 0U) {
            ++s_playback_sequence;
        }
        if (!post_command(
                APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST,
                current->item_id, s_playback_sequence)) {
            return;
        }
        s_preview_item_id = current->item_id;
        s_preview_request_sequence = s_playback_sequence;
    }
    if (s_player != NULL ||
        s_state.playback_permission !=
            APP_UI_WALLPAPER_PLAYBACK_ALLOWED ||
        s_state.playback_item_id != s_preview_item_id ||
        s_state.playback_request_sequence !=
            s_preview_request_sequence) {
        return;
    }
    if (bsp_wallpaper_animation_start(
            current->blob_key, s_preview_generation,
            &s_player) != ESP_OK || s_player == NULL) {
        preview_stop();
        return;
    }
    s_player_stopped = false;
    s_preview_timer = lv_timer_create(
        preview_timer_cb, HOME_WALLPAPER_FRAME_DELAY_MS, NULL);
    if (s_preview_timer == NULL) {
        preview_stop();
    }
}

static bool render_selected(void)
{
    if (s_leaving) {
        return false;
    }
    const uint32_t selected = s_state.carousel.selected_item_id;
    home_cache_entry_t *entry = cache_find(selected);
    if (s_current_image == NULL || entry == NULL ||
        entry->state != HOME_CACHE_READY ||
        entry->descriptor == NULL) {
        return false;
    }
    if (s_presented_item_id != selected) {
        preview_stop();
        lv_image_set_src(s_current_image, entry->descriptor);
        s_presented_item_id = selected;
    }
    maybe_start_preview();
    return true;
}

static void schedule_load(void);

static void load_timer_cb(lv_timer_t *timer)
{
    const uint32_t generation = s_load_generation;
    if (timer != s_load_timer) {
        return;
    }
    s_load_timer = NULL;
    lv_timer_del(timer);
    if (generation != s_cache_generation) {
        return;
    }
    home_cache_entry_t *entry = NULL;
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        if (s_cache[index].state == HOME_CACHE_EMPTY) {
            entry = &s_cache[index];
            break;
        }
    }
    if (entry == NULL) {
        return;
    }
    entry->state = HOME_CACHE_LOADING;
    const esp_err_t result =
        entry->item.media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
            ? bsp_wallpaper_animation_cover_load(
                  entry->item.blob_key, &entry->image)
            : bsp_wallpaper_image_load_rgb565(
                  entry->item.blob_key, &entry->image);
    if (generation != s_cache_generation) {
        bsp_wallpaper_image_release(&entry->image);
        return;
    }
    if (result == ESP_OK &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        entry->descriptor = &entry->image.descriptor;
        entry->state = HOME_CACHE_READY;
    } else {
        bsp_wallpaper_image_release(&entry->image);
        entry->state = HOME_CACHE_FAILED;
    }
    const uint32_t old_presented = s_presented_item_id;
    if (render_selected() && old_presented != s_presented_item_id) {
        home_cache_entry_t *old = cache_find(old_presented);
        if (old != NULL && old->state == HOME_CACHE_STALE) {
            cache_release(old);
        }
    }
    populate_missing_desired();
    schedule_load();
}

static void schedule_load(void)
{
    if (s_leaving || s_load_timer != NULL ||
        s_current_image == NULL) {
        return;
    }
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        if (s_cache[index].state == HOME_CACHE_EMPTY) {
            s_load_generation = s_cache_generation;
            s_load_timer = lv_timer_create(
                load_timer_cb, HOME_WALLPAPER_LOAD_DELAY_MS, NULL);
            return;
        }
    }
}

static home_cache_entry_t *cache_empty_slot(void)
{
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        if (s_cache[index].item.item_id == 0U) {
            return &s_cache[index];
        }
    }
    return NULL;
}

static void populate_missing_desired(void)
{
    for (uint8_t index = 0U; index < s_desired_count; ++index) {
        const app_ui_wallpaper_item_t *item = desired_item(index);
        home_cache_entry_t *entry = cache_find(s_desired_ids[index]);
        if (item == NULL) {
            continue;
        }
        if (entry != NULL && item_identity_equal(&entry->item, item)) {
            continue;
        }
        if (entry != NULL) {
            cache_release(entry);
        }
        entry = cache_empty_slot();
        if (entry == NULL) {
            continue;
        }
        entry->item = *item;
        entry->item.name[APP_UI_WALLPAPER_NAME_BYTES - 1U] = '\0';
        entry->item.blob_key[
            APP_UI_WALLPAPER_BLOB_KEY_BYTES - 1U] = '\0';
        entry->owned = item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM;
        if (!entry->owned) {
            entry->descriptor = wallpaper_asset_registry_find(
                item->blob_key);
            entry->state = entry->descriptor != NULL
                ? HOME_CACHE_READY : HOME_CACHE_FAILED;
        } else {
            entry->state = HOME_CACHE_EMPTY;
        }
    }
}

static void reconcile_cache(void)
{
    uint32_t desired[HOME_WALLPAPER_SLOT_COUNT] = {0};
    uint8_t desired_count = 0U;
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        const app_ui_wallpaper_slot_t *slot = slot_at(&s_state, index);
        if (slot == NULL || slot->valid == 0U ||
            slot->item.available == 0U || slot->item.item_id == 0U) {
            continue;
        }
        bool duplicate = false;
        for (uint8_t prior = 0U; prior < desired_count; ++prior) {
            duplicate = duplicate ||
                desired[prior] == slot->item.item_id;
        }
        if (!duplicate) {
            desired[desired_count++] = slot->item.item_id;
        }
    }
    bool changed = desired_count != s_desired_count ||
                   memcmp(desired, s_desired_ids,
                          sizeof(desired)) != 0;
    for (uint8_t index = 0U; index < desired_count; ++index) {
        const app_ui_wallpaper_item_t *item = NULL;
        for (uint8_t slot_index = 0U;
             slot_index < HOME_WALLPAPER_SLOT_COUNT; ++slot_index) {
            const app_ui_wallpaper_slot_t *slot =
                slot_at(&s_state, slot_index);
            if (slot != NULL && slot->valid != 0U &&
                slot->item.item_id == desired[index]) {
                item = &slot->item;
                break;
            }
        }
        changed = changed ||
            !item_identity_equal(
                cache_find(desired[index]) != NULL
                    ? &cache_find(desired[index])->item : NULL,
                item);
    }
    if (!changed) {
        (void)render_selected();
        schedule_load();
        return;
    }
    if (s_load_timer != NULL) {
        lv_timer_del(s_load_timer);
        s_load_timer = NULL;
    }
    ++s_cache_generation;
    if (s_cache_generation == 0U) {
        ++s_cache_generation;
    }
    memcpy(s_desired_ids, desired, sizeof(desired));
    s_desired_count = desired_count;
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        home_cache_entry_t *entry = &s_cache[index];
        if (entry->item.item_id != 0U &&
            !desired_contains(entry->item.item_id)) {
            entry->state = HOME_CACHE_STALE;
        }
    }
    for (uint8_t index = 0U; index < HOME_WALLPAPER_SLOT_COUNT;
         ++index) {
        if (s_cache[index].state == HOME_CACHE_STALE &&
            s_cache[index].item.item_id != s_presented_item_id) {
            cache_release(&s_cache[index]);
        }
    }
    populate_missing_desired();
    const uint32_t old_presented = s_presented_item_id;
    if (render_selected() && old_presented != s_presented_item_id) {
        home_cache_entry_t *old = cache_find(old_presented);
        if (old != NULL && old->state == HOME_CACHE_STALE) {
            cache_release(old);
        }
        populate_missing_desired();
    }
    schedule_load();
}

static void slide_done_cb(lv_anim_t *animation)
{
    (void)animation;
    s_sliding = false;
    const uint32_t selected = s_pending_item_id;
    if (selected == 0U) {
        rollback_pending_selection();
        return;
    }
    if (!post_command(
            APP_UI_CMD_WALLPAPER_SELECT, selected, 0U)) {
        s_pending_select_cancel = true;
        (void)ensure_command_retry_timer();
        return;
    }
    cancel_select_ack_timer();
    s_select_ack_timer = lv_timer_create(
        select_ack_timeout_cb,
        HOME_WALLPAPER_SELECT_ACK_TIMEOUT_MS, NULL);
    if (s_select_ack_timer == NULL) {
        s_pending_select_cancel = true;
        if (!ensure_command_retry_timer()) {
            /* NEXT/PREV is already authoritative. With no durable retry
             * vehicle, make one immediate typed cancellation attempt while
             * keeping the visual transition pending if it still fails. */
            if (retry_select_cancel()) {
                complete_selection_rollback();
            }
        }
    }
}

bool ui_page_home_wallpaper_build(lv_obj_t *screen)
{
    if (screen == NULL || s_current_image != NULL ||
        s_incoming_image != NULL) {
        return false;
    }
    s_current_image = lv_image_create(screen);
    s_incoming_image = lv_image_create(screen);
    if (s_current_image == NULL || s_incoming_image == NULL) {
        ui_page_home_wallpaper_destroy();
        return false;
    }
    lv_obj_align(s_current_image, LV_ALIGN_CENTER, 0, 0);
    lv_obj_align(s_incoming_image, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_x(s_incoming_image, ui_metrics_width());
    lv_obj_remove_flag(
        s_current_image,
        LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(
        s_incoming_image,
        LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(
        s_current_image, image_event_cb, LV_EVENT_DRAW_POST, NULL);
    lv_obj_add_event_cb(
        s_current_image, image_event_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(
        s_incoming_image, image_event_cb, LV_EVENT_DRAW_POST, NULL);
    lv_obj_add_event_cb(
        s_incoming_image, image_event_cb, LV_EVENT_DELETE, NULL);
    reconcile_cache();
    if (!post_command(
            APP_UI_CMD_WALLPAPER_CATALOG_REQUEST, 0U, 0U)) {
        ui_page_home_wallpaper_destroy();
        return false;
    }
    return true;
}

void ui_page_home_wallpaper_destroy(void)
{
    preview_stop();
    cancel_select_ack_timer();
    if (s_load_timer != NULL) {
        lv_timer_del(s_load_timer);
        s_load_timer = NULL;
    }
    cache_release_all();
    s_current_image = NULL;
    s_incoming_image = NULL;
    s_sliding = false;
    s_sheet_obscured = false;
    s_leaving = false;
    s_obscured = s_rebind_obscured;
    s_presented_item_id = 0U;
    s_pending_item_id = 0U;
    s_pending_direction = 0;
    if (s_pending_select_cancel) {
        (void)retry_select_cancel();
    }
    (void)ensure_command_retry_timer();
}

void ui_page_home_wallpaper_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->version != APP_UI_MSG_VERSION ||
        message->size != sizeof(*message) ||
        message->type != APP_UI_STATE_WALLPAPER ||
        message->app_id != APP_ID_WALLPAPER ||
        (s_state_seen &&
         (int32_t)(message->sequence - s_state_sequence) < 0)) {
        return;
    }
    const uint32_t old_selected = s_state.carousel.selected_item_id;
    s_state = message->payload.wallpaper;
    s_state_sequence = message->sequence;
    s_state_seen = true;
    if (s_select_cancel_waiting_ack &&
        s_state.carousel.transition_active == 0U) {
        s_select_cancel_waiting_ack = false;
        (void)ensure_command_retry_timer();
    }
    if (s_pending_item_id != 0U &&
        s_state.carousel.transition_active == 0U) {
        cancel_select_ack_timer();
        s_pending_select_cancel = false;
        s_select_cancel_waiting_ack = false;
        (void)ensure_command_retry_timer();
        if (s_state.carousel.selected_item_id == s_pending_item_id &&
            s_state.carousel.current.valid != 0U &&
            s_state.carousel.current.item.item_id ==
                s_pending_item_id) {
            lv_obj_t *temporary = s_current_image;
            s_current_image = s_incoming_image;
            s_incoming_image = temporary;
            s_presented_item_id = s_pending_item_id;
            s_pending_item_id = 0U;
            s_pending_direction = 0;
        } else {
            rollback_pending_selection();
        }
    }
    if (old_selected != 0U &&
        old_selected != s_state.carousel.selected_item_id) {
        preview_stop();
    }
    reconcile_cache();
}

bool ui_page_home_wallpaper_move(int8_t direction)
{
    if ((direction != -1 && direction != 1) || s_sliding ||
        s_pending_item_id != 0U || command_retry_pending() ||
        s_obscured || s_current_image == NULL ||
        s_incoming_image == NULL ||
        s_state.carousel.total_count <= 1U) {
        return false;
    }
    const app_ui_wallpaper_slot_t *target = direction > 0
        ? &s_state.carousel.next : &s_state.carousel.previous;
    home_cache_entry_t *entry = target->valid != 0U
        ? cache_find(target->item.item_id) : NULL;
    if (entry == NULL || entry->state != HOME_CACHE_READY ||
        entry->descriptor == NULL) {
        return false;
    }
    preview_stop();
    if (!post_command(
            direction > 0 ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
                          : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
            0U, 0U)) {
        return false;
    }
    s_pending_item_id = target->item.item_id;
    s_pending_direction = direction;
    s_sliding = true;
    lv_image_set_src(s_incoming_image, entry->descriptor);
    lv_lib_anim_slide_swap(
        s_current_image, s_incoming_image,
        direction > 0 ? ui_metrics_width()
                      : -ui_metrics_width(),
        HOME_WALLPAPER_SLIDE_MS, slide_done_cb);
    return true;
}

bool ui_page_home_wallpaper_input_locked(void)
{
    return s_sliding || s_pending_item_id != 0U ||
           s_state.carousel.transition_active != 0U ||
           command_retry_pending() || s_obscured ||
           s_current_image == NULL || s_incoming_image == NULL;
}

void ui_page_home_wallpaper_set_obscured(bool obscured)
{
    s_sheet_obscured = obscured;
    update_obscured();
}

void ui_page_home_wallpaper_set_rebind_visible(bool visible)
{
    s_rebind_obscured = visible;
    update_obscured();
}

void ui_page_home_wallpaper_will_leave(void)
{
    s_leaving = true;
    update_obscured();
}

void ui_page_home_wallpaper_did_hide(void)
{
    if (s_current_image == NULL || s_incoming_image == NULL) {
        return;
    }
    if (s_load_timer != NULL) {
        lv_timer_del(s_load_timer);
        s_load_timer = NULL;
    }
    ++s_cache_generation;
    if (s_cache_generation == 0U) {
        ++s_cache_generation;
    }
    /* SCREEN_UNLOADED means the retained Home screen is no longer borrowed
     * by the display. Clear player/cache-backed descriptors before releasing
     * their storage, then allow the asynchronous STOP retire timer to finish. */
    lv_image_set_src(s_current_image, NULL);
    lv_image_set_src(s_incoming_image, NULL);
    release_retired_frames_for(s_current_image);
    release_retired_frames_for(s_incoming_image);
    release_frame(&s_current_frame);
    destroy_player_if_stopped();
    if (s_player == NULL) {
        cancel_preview_retire_timer();
    }
    cache_release_all();
    s_presented_item_id = 0U;
}

void ui_page_home_wallpaper_did_enter(void)
{
    s_leaving = false;
    update_obscured();
    reconcile_cache();
}
