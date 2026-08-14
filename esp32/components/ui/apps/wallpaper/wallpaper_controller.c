#include "wallpaper_controller.h"
#include "ui_metrics.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_image.h"
#include "bsp_wallpaper_animation.h"
#include "lv_lib_pm.h"
#include "wallpaper_asset_registry.h"
#include "wallpaper_view.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
static const char *TAG = "wallpaper_cache";
#define WALLPAPER_CACHE_LOG(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define WALLPAPER_CACHE_LOG(...) ((void)0)
extern uint64_t wallpaper_controller_host_now_us(void);
#endif

#define WALLPAPER_CACHE_WARM_FRAME_DELAY_MS 20U
#define WALLPAPER_PREVIEW_FRAME_DELAY_MS 16U
#define WALLPAPER_PREVIEW_RETIRE_DELAY_MS 20U
#define WALLPAPER_RADIO_STOP_RETRY_DELAY_MS 20U
#define WALLPAPER_PREVIEW_MAX_OUTSTANDING_FRAMES 3U
#define WALLPAPER_CAROUSEL_SLOTS 3U

static lv_obj_t *s_face;
/* Runtime-owned state; the remaining globals below are management chrome. */
#define s_runtime (*wallpaper_runtime_shared())
#define s_state (s_runtime.state)
#define s_cache (s_runtime.image_cache)
#define s_presented_current_item_id (s_runtime.presented_current_item_id)
#define s_presented_neighbor_id (s_runtime.presented_neighbor_id)
#define s_presented_neighbor_direction \
    (s_runtime.presented_neighbor_direction)
#define s_rendered (s_runtime.rendered)
#define s_exit_dispatched (s_runtime.exit_dispatched)
#define s_local_image_error (s_runtime.local_image_error)
#define s_state_sequence (s_runtime.state_sequence)
#define s_deferred_state (s_runtime.deferred_state)
#define s_deferred_state_valid (s_runtime.deferred_state_valid)
#define s_session_active (s_runtime.session_active)
#define s_state_seen (s_runtime.state_seen)
#define s_reentry_requires_newer (s_runtime.reentry_requires_newer)
#define s_session_sequence_floor_valid \
    (s_runtime.session_sequence_floor_valid)
#define s_session_sequence_floor (s_runtime.session_sequence_floor)
#define s_cache_warm_timer (s_runtime.cache_warm_timer)
#define s_cache_warm_timer_generation \
    (s_runtime.cache_warm_timer_generation)
#define s_fallback_item_id (s_runtime.fallback_item_id)
#define s_fallback_source_item_id (s_runtime.fallback_source_item_id)
#define s_fallback_visible_index (s_runtime.fallback_visible_index)
#define s_fallback_select_pending_id \
    (s_runtime.fallback_select_pending_id)
#define s_fallback_select_pending_source_id \
    (s_runtime.fallback_select_pending_source_id)
#define s_committed_select_pending_id \
    (s_runtime.committed_select_pending_id)
#define s_animation_player (s_runtime.animation_player)
#define s_preview_timer (s_runtime.preview_timer)
#define s_preview_retire_timer (s_runtime.preview_retire_timer)
#define s_preview_generation (s_runtime.preview_generation)
#define s_preview_item_id (s_runtime.preview_item_id)
#define s_preview_stop_item_id (s_runtime.preview_stop_item_id)
#define s_preview_request_sequence (s_runtime.preview_request_sequence)
#define s_playback_command_sequence (s_runtime.playback_command_sequence)
#define s_preview_active (s_runtime.preview_active)
#define s_preview_stop_posted (s_runtime.preview_stop_posted)
#define s_preview_failure (s_runtime.preview_failure)
#define s_preview_frame_tokens (s_runtime.preview_frame_tokens)
#define s_preview_frame_token_count (s_runtime.preview_frame_token_count)
static bool s_radio_requested;
static lv_timer_t *s_radio_stop_retry_timer;

static void render(void);
static void cache_warm_next(void *raw_generation);
static void cache_warm_timer_cb(lv_timer_t *timer);
static void apply_state_message(const app_ui_msg_t *message);
static const app_ui_wallpaper_item_t *resolve_visible_index(
    uint16_t visible_index);
static const app_ui_wallpaper_item_t *resolve_item_id_from(
    const app_ui_wallpaper_state_t *state, uint32_t item_id);
static const wallpaper_cache_entry_t *cache_find_ready(
    uint32_t item_id);
static void preview_stop(void);
static void preview_poll_timer_cb(lv_timer_t *timer);
static void preview_retire_timer_cb(lv_timer_t *timer);
static void radio_stop_retry_timer_cb(lv_timer_t *timer);
static bool post_command(
    app_ui_command_type_t type, uint32_t item_id);

static void cancel_radio_stop_retry(void)
{
    if (s_radio_stop_retry_timer != NULL) {
        lv_timer_del(s_radio_stop_retry_timer);
        s_radio_stop_retry_timer = NULL;
    }
}

static bool post_radio_stop(void)
{
    if (!s_radio_requested) {
        cancel_radio_stop_retry();
        return true;
    }
    if (post_command(APP_UI_CMD_WALLPAPER_RADIO_STOP, 0U)) {
        s_radio_requested = false;
        cancel_radio_stop_retry();
        return true;
    }
    if (s_radio_stop_retry_timer == NULL) {
        s_radio_stop_retry_timer = lv_timer_create(
            radio_stop_retry_timer_cb,
            WALLPAPER_RADIO_STOP_RETRY_DELAY_MS, NULL);
    }
    return false;
}

static void radio_stop_retry_timer_cb(lv_timer_t *timer)
{
    if (timer == s_radio_stop_retry_timer) {
        (void)post_radio_stop();
    }
}

static uint64_t preview_now_us(void)
{
#ifdef ESP_PLATFORM
    return (uint64_t)esp_timer_get_time();
#else
    return wallpaper_controller_host_now_us();
#endif
}

static void reset_fallback_selection(void)
{
    s_presented_current_item_id = 0U;
    s_fallback_item_id = 0U;
    s_fallback_source_item_id = 0U;
    s_fallback_visible_index = 0U;
    s_fallback_select_pending_id = 0U;
    s_fallback_select_pending_source_id = 0U;
    s_committed_select_pending_id = 0U;
}

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

static bool post_playback_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    ++s_playback_command_sequence;
    if (s_playback_command_sequence == 0U) {
        ++s_playback_command_sequence;
    }
    command.sequence = s_playback_command_sequence;
    command.payload.wallpaper_item.item_id = item_id;
    if (app_ui_command_post(&command) != ESP_OK) {
        return false;
    }
    if (type == APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
        s_preview_request_sequence = command.sequence;
    }
    return true;
}

static const app_ui_wallpaper_item_t *preview_item(void)
{
    return resolve_item_id_from(&s_state, s_preview_item_id);
}

static void cancel_preview_poll(void)
{
    if (s_preview_timer != NULL) {
        lv_timer_del(s_preview_timer);
        s_preview_timer = NULL;
    }
}

static bool preview_frame_token_add(uint8_t slot, uint32_t sequence)
{
    if (sequence == 0U ||
        s_preview_frame_token_count >=
            WALLPAPER_PREVIEW_MAX_OUTSTANDING_FRAMES) {
        return false;
    }
    for (uint8_t index = 0U; index < s_preview_frame_token_count;
         ++index) {
        if (s_preview_frame_tokens[index].slot == slot &&
            s_preview_frame_tokens[index].sequence == sequence) {
            return false;
        }
    }
    s_preview_frame_tokens[s_preview_frame_token_count++] =
        (wallpaper_runtime_frame_token_t){
            .slot = slot, .sequence = sequence};
    return true;
}

static bool preview_frame_token_take(uint8_t slot, uint32_t sequence)
{
    if (sequence == 0U) {
        return false;
    }
    for (uint8_t index = 0U; index < s_preview_frame_token_count;
         ++index) {
        if (s_preview_frame_tokens[index].slot == slot &&
            s_preview_frame_tokens[index].sequence == sequence) {
            --s_preview_frame_token_count;
            s_preview_frame_tokens[index] =
                s_preview_frame_tokens[s_preview_frame_token_count];
            return true;
        }
    }
    return false;
}

static bool preview_destroy_if_stopped(void)
{
    if (s_animation_player == NULL ||
        s_preview_frame_token_count != 0U ||
        !bsp_wallpaper_animation_take_stopped(
            s_animation_player, NULL)) {
        return false;
    }
    bsp_wallpaper_animation_destroy(s_animation_player);
    s_animation_player = NULL;
    return true;
}

static bool preview_post_pending_stop(void)
{
    if (s_preview_stop_item_id == 0U) {
        return true;
    }
    if (!post_playback_command(
            APP_UI_CMD_WALLPAPER_PLAYBACK_STOP,
            s_preview_stop_item_id)) {
        return false;
    }
    s_preview_stop_item_id = 0U;
    s_preview_stop_posted = true;
    return true;
}

static bool preview_retirement_complete(void)
{
    return s_animation_player == NULL &&
           s_preview_stop_item_id == 0U;
}

static void cancel_preview_retirement(void)
{
    if (s_preview_retire_timer != NULL) {
        lv_timer_t *retire_timer = s_preview_retire_timer;
        s_preview_retire_timer = NULL;
        lv_timer_del(retire_timer);
    }
}

static void preview_retire_timer_cb(lv_timer_t *timer)
{
    if (timer != s_preview_retire_timer) {
        return;
    }
    (void)preview_post_pending_stop();
    (void)preview_destroy_if_stopped();
    if (preview_retirement_complete()) {
        s_preview_retire_timer = NULL;
        lv_timer_del(timer);
        return;
    }
}

static void preview_stop(void)
{
    cancel_preview_poll();
    ++s_preview_generation;
    if (s_preview_generation == 0U) {
        ++s_preview_generation;
    }
    if (s_animation_player != NULL) {
        bsp_wallpaper_animation_request_stop(s_animation_player);
    }
    if (!s_preview_stop_posted && s_preview_item_id != 0U) {
        s_preview_stop_item_id = s_preview_item_id;
        (void)preview_post_pending_stop();
    }
    s_preview_active = false;
    s_preview_item_id = 0U;
    s_preview_request_sequence = 0U;
    (void)preview_destroy_if_stopped();
    if (preview_retirement_complete()) {
        cancel_preview_retirement();
    }
    if (!preview_retirement_complete() &&
        s_preview_retire_timer == NULL) {
        s_preview_retire_timer = lv_timer_create(
            preview_retire_timer_cb,
            WALLPAPER_PREVIEW_RETIRE_DELAY_MS, NULL);
    }
}

static void preview_poll_timer_cb(lv_timer_t *timer)
{
    if (timer != s_preview_timer || !s_preview_active ||
        s_animation_player == NULL) {
        return;
    }
    bsp_wallpaper_animation_frame_t frame = {0};
    if (!bsp_wallpaper_animation_poll_frame(
            s_animation_player, preview_now_us(), &frame)) {
        if (bsp_wallpaper_animation_take_stopped(
                s_animation_player, NULL)) {
            s_preview_failure = true;
            preview_stop();
            render();
        }
        return;
    }
    if (frame.generation != s_preview_generation ||
        frame.descriptor == NULL ||
        !preview_frame_token_add(frame.slot, frame.sequence)) {
        bsp_wallpaper_animation_release_frame(
            s_animation_player, frame.slot, frame.sequence);
        return;
    }
    /* Register before passing ownership to DISPLAY. */
    if (!wallpaper_view_set_preview_frame(
            frame.descriptor, frame.slot, frame.sequence)) {
        (void)preview_frame_token_take(frame.slot, frame.sequence);
        bsp_wallpaper_animation_release_frame(
            s_animation_player, frame.slot, frame.sequence);
    }
}

static bool preview_permission_matches_current(void)
{
    return s_session_active && s_preview_active &&
           s_preview_item_id != 0U &&
           s_preview_request_sequence != 0U &&
           s_state.playback_item_id == s_preview_item_id &&
           s_state.playback_request_sequence ==
               s_preview_request_sequence;
}

static void maybe_start_preview(void)
{
    if (!preview_permission_matches_current() ||
        s_animation_player != NULL ||
        s_state.playback_permission !=
            APP_UI_WALLPAPER_PLAYBACK_ALLOWED) {
        return;
    }
    const app_ui_wallpaper_item_t *item = preview_item();
    if (item == NULL ||
        item->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION ||
        bsp_wallpaper_animation_start(
            item->blob_key, s_preview_generation,
            &s_animation_player) != ESP_OK ||
        s_animation_player == NULL) {
        s_preview_failure = true;
        cancel_preview_poll();
        preview_stop();
        return;
    }
    s_preview_timer = lv_timer_create(
        preview_poll_timer_cb, WALLPAPER_PREVIEW_FRAME_DELAY_MS, NULL);
    if (s_preview_timer == NULL) {
        s_preview_failure = true;
        bsp_wallpaper_animation_request_stop(s_animation_player);
        preview_stop();
    }
}

static bool preview_request(uint32_t item_id, void *context)
{
    (void)context;
    const wallpaper_cache_entry_t *entry = cache_find_ready(item_id);
    if (entry == NULL ||
        entry->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION ||
        s_preview_active || s_animation_player != NULL ||
        s_preview_stop_item_id != 0U) {
        return false;
    }
    ++s_preview_generation;
    if (s_preview_generation == 0U) {
        ++s_preview_generation;
    }
    s_preview_active = true;
    s_preview_failure = false;
    s_preview_stop_posted = false;
    s_preview_item_id = item_id;
    if (!post_playback_command(
            APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST, item_id)) {
        preview_stop();
        return false;
    }
    render();
    return true;
}

static void preview_close(void *context)
{
    (void)context;
    preview_stop();
    render();
}

static void preview_frame_draw_complete(
    uint8_t slot, uint32_t sequence, void *context)
{
    (void)context;
    if (s_animation_player == NULL ||
        !preview_frame_token_take(slot, sequence)) {
        return;
    }
    bsp_wallpaper_animation_release_frame(
        s_animation_player, slot, sequence);
    (void)preview_destroy_if_stopped();
    if (preview_retirement_complete()) {
        cancel_preview_retirement();
    }
}

static const app_ui_wallpaper_slot_t *carousel_slot_at(
    const app_ui_wallpaper_state_t *state, uint8_t index)
{
    if (state == NULL) {
        return NULL;
    }
    if (index == 0U) {
        return &state->carousel.previous;
    }
    if (index == 1U) {
        return &state->carousel.current;
    }
    return index == 2U ? &state->carousel.next : NULL;
}

static const app_ui_wallpaper_item_t *resolve_visible_index_from(
    const app_ui_wallpaper_state_t *state,
    uint16_t visible_index)
{
    for (uint8_t index = 0U; index < WALLPAPER_CAROUSEL_SLOTS;
         ++index) {
        const app_ui_wallpaper_slot_t *slot =
            carousel_slot_at(state, index);
        if (slot != NULL && slot->valid != 0U &&
            slot->visible_index == visible_index &&
            slot->item.available != 0U) {
            return &slot->item;
        }
    }
    return NULL;
}

static const app_ui_wallpaper_item_t *resolve_item_id_from(
    const app_ui_wallpaper_state_t *state, uint32_t item_id)
{
    if (item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U; index < WALLPAPER_CAROUSEL_SLOTS;
         ++index) {
        const app_ui_wallpaper_slot_t *slot =
            carousel_slot_at(state, index);
        if (slot != NULL && slot->valid != 0U &&
            slot->item.available != 0U &&
            slot->item.item_id == item_id) {
            return &slot->item;
        }
    }
    return NULL;
}

static const app_ui_wallpaper_item_t *resolve_visible_index(
    uint16_t visible_index)
{
    return resolve_visible_index_from(&s_state, visible_index);
}

static wallpaper_cache_entry_t *cache_find(uint32_t item_id)
{
    if (item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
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

static bool cache_all_visible_items_failed(void)
{
    bool any_visible = false;
    uint32_t seen[WALLPAPER_CAROUSEL_SLOTS] = {0};
    uint8_t seen_count = 0U;
    for (uint8_t index = 0U; index < WALLPAPER_CAROUSEL_SLOTS;
         ++index) {
        const app_ui_wallpaper_slot_t *slot =
            carousel_slot_at(&s_state, index);
        if (slot == NULL || slot->valid == 0U ||
            slot->item.available == 0U) {
            continue;
        }
        bool duplicate = false;
        for (uint8_t prior = 0U; prior < seen_count; ++prior) {
            duplicate = duplicate ||
                seen[prior] == slot->item.item_id;
        }
        if (duplicate) {
            continue;
        }
        seen[seen_count++] = slot->item.item_id;
        any_visible = true;
        const wallpaper_cache_entry_t *entry =
            cache_find(slot->item.item_id);
        if (entry == NULL ||
            entry->state != WALLPAPER_CACHE_FAILED) {
            return false;
        }
    }
    return any_visible;
}

static const wallpaper_cache_entry_t *cache_find_fallback_ready(
    uint16_t *visible_index)
{
    if (visible_index == NULL ||
        s_state.carousel.total_count <= 1U) {
        return NULL;
    }
    const app_ui_wallpaper_slot_t *fallbacks[] = {
        &s_state.carousel.next, &s_state.carousel.previous};
    for (uint8_t index = 0U; index < 2U; ++index) {
        const app_ui_wallpaper_slot_t *slot = fallbacks[index];
        const wallpaper_cache_entry_t *entry =
            slot->valid != 0U
                ? cache_find_ready(slot->item.item_id) : NULL;
        if (entry != NULL) {
            *visible_index = slot->visible_index;
            return entry;
        }
    }
    return NULL;
}

static uint32_t effective_selected_item_id(void)
{
    if (s_presented_current_item_id != 0U) {
        return s_presented_current_item_id;
    }
    return s_fallback_item_id != 0U &&
                   s_fallback_source_item_id ==
                       s_state.carousel.selected_item_id
               ? s_fallback_item_id
               : s_state.carousel.selected_item_id;
}

static uint16_t effective_focused_visible_index(void)
{
    return s_fallback_item_id != 0U &&
                   s_fallback_source_item_id ==
                       s_state.carousel.selected_item_id
               ? s_fallback_visible_index
               : s_state.carousel.selected_visible_index;
}

static void clear_presented_neighbor(void)
{
    s_presented_neighbor_id = 0U;
    s_presented_neighbor_direction = 0;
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
    if (entry->media_kind !=
        (item->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
             ? APP_UI_WALLPAPER_MEDIA_ANIMATION
             : APP_UI_WALLPAPER_MEDIA_STATIC)) {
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
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
        cache_release_entry(&s_cache.entries[index]);
    }
    memset(&s_cache, 0, sizeof(s_cache));
    s_cache.generation = generation;
    clear_presented_neighbor();
}

static bool cache_state_is_bounded(
    const app_ui_wallpaper_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    if (state->carousel.total_count == 0U) {
        return state->carousel.previous.valid == 0U &&
               state->carousel.current.valid == 0U &&
               state->carousel.next.valid == 0U;
    }
    return state->carousel.previous.valid != 0U &&
           state->carousel.current.valid != 0U &&
           state->carousel.next.valid != 0U &&
           state->carousel.current.item.available != 0U &&
           state->carousel.current.item.item_id ==
               state->carousel.selected_item_id &&
           state->carousel.current.visible_index ==
               state->carousel.selected_visible_index;
}

static const app_ui_wallpaper_item_t *cache_desired_item_at(
    const app_ui_wallpaper_state_t *state, uint8_t index)
{
    if (state == NULL || index >= WALLPAPER_CAROUSEL_SLOTS) {
        return NULL;
    }
    static const uint8_t order[WALLPAPER_CAROUSEL_SLOTS] = {
        1U, 0U, 2U};
    uint32_t seen[WALLPAPER_CAROUSEL_SLOTS] = {0};
    uint8_t seen_count = 0U;
    for (uint8_t cursor = 0U; cursor < WALLPAPER_CAROUSEL_SLOTS;
         ++cursor) {
        const app_ui_wallpaper_slot_t *slot =
            carousel_slot_at(state, order[cursor]);
        if (slot == NULL || slot->valid == 0U ||
            slot->item.available == 0U ||
            slot->item.item_id == 0U) {
            continue;
        }
        bool duplicate = false;
        for (uint8_t prior = 0U; prior < seen_count; ++prior) {
            duplicate = duplicate ||
                seen[prior] == slot->item.item_id;
        }
        if (duplicate) {
            continue;
        }
        if (seen_count == index) {
            return &slot->item;
        }
        seen[seen_count++] = slot->item.item_id;
    }
    return NULL;
}

static uint8_t cache_desired_count(
    const app_ui_wallpaper_state_t *state)
{
    uint8_t count = 0U;
    while (count < WALLPAPER_CAROUSEL_SLOTS &&
           cache_desired_item_at(state, count) != NULL) {
        ++count;
    }
    return count;
}

static bool cache_reconcile_desired(
    const app_ui_wallpaper_state_t *state)
{
    const bool bounded = cache_state_is_bounded(state);
    const uint8_t desired_count =
        bounded ? cache_desired_count(state) : 0U;
    uint32_t desired_ids[WALLPAPER_CAROUSEL_SLOTS] = {0};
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
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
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
         entry_index < WALLPAPER_CAROUSEL_SLOTS;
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
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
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
             entry_index < WALLPAPER_CAROUSEL_SLOTS;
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
        entry->media_kind =
            item->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
                ? APP_UI_WALLPAPER_MEDIA_ANIMATION
                : APP_UI_WALLPAPER_MEDIA_STATIC;
        (void)snprintf(
            entry->name, sizeof(entry->name), "%s",
            item->name[0] == '\0' ? "Wallpaper" : item->name);
        (void)snprintf(
            entry->blob_key, sizeof(entry->blob_key),
            "%s", item->blob_key);
        if (entry->custom) {
            entry->state = WALLPAPER_CACHE_EMPTY;
        } else {
            entry->descriptor = wallpaper_asset_registry_find(
                item->blob_key);
            entry->state = entry->descriptor != NULL
                ? WALLPAPER_CACHE_READY : WALLPAPER_CACHE_FAILED;
            if (entry->descriptor == NULL) {
                success = false;
                s_cache.any_failed = true;
            }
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

#ifdef ESP_PLATFORM
static size_t cache_owned_custom_bytes(void)
{
    size_t total = 0U;
    for (uint8_t index = 0U;
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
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
    if (!s_cache.warming || s_cache.warm_scheduled ||
        s_cache_warm_timer != NULL) {
        return false;
    }
    s_cache_warm_timer_generation = s_cache.generation;
    s_cache_warm_timer = lv_timer_create(
        cache_warm_timer_cb,
        WALLPAPER_CACHE_WARM_FRAME_DELAY_MS, NULL);
    if (s_cache_warm_timer == NULL) {
        return false;
    }
    s_cache.warm_scheduled = true;
    WALLPAPER_CACHE_LOG(
        "warm scheduled generation=%lu cursor=%u",
        (unsigned long)s_cache.generation,
        (unsigned)s_cache.warm_cursor);
    return true;
}

static void cache_warm_timer_cb(lv_timer_t *timer)
{
    const bool current = timer == s_cache_warm_timer;
    const uint32_t generation = s_cache_warm_timer_generation;
    lv_timer_del(timer);
    if (!current) {
        return;
    }
    s_cache_warm_timer = NULL;
    s_cache.warm_scheduled = false;
    cache_warm_next((void *)(uintptr_t)generation);
}

static void cancel_cache_warm(void)
{
    if (s_cache_warm_timer != NULL) {
        lv_timer_del(s_cache_warm_timer);
        s_cache_warm_timer = NULL;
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
         index < WALLPAPER_CAROUSEL_SLOTS; ++index) {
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
    if (lv_lib_pm_transition_active()) {
        (void)schedule_cache_warm();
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
    entry->attempt_sequence = s_state_sequence;
#ifdef ESP_PLATFORM
    const int64_t started_us = esp_timer_get_time();
#endif
    WALLPAPER_CACHE_LOG(
        "warm start item=%lu key=%s",
        (unsigned long)entry->item_id, entry->blob_key);
    const esp_err_t result =
        entry->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
            ? bsp_wallpaper_animation_cover_load(
                  entry->blob_key, &entry->image)
            : bsp_wallpaper_image_load_rgb565(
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

static bool rebind_active_for(
    const app_ui_wallpaper_state_t *state)
{
    return state != NULL &&
           (state->rebind_state == APP_UI_WALLPAPER_REBIND_ARMED ||
            state->rebind_state == APP_UI_WALLPAPER_REBIND_PAIRING) &&
           state->rebind_seconds_remaining >= 1U &&
           state->rebind_seconds_remaining <= 30U &&
           six_digit_passkey(state->passkey_text);
}

static void format_status(
    wallpaper_view_render_data_t *data)
{
    const char *status = "";
    const char *detail = "";
    data->transfer_percent = transfer_percent(&s_state);
    data->transfer_visible = false;
    data->status_visible = false;
    if (s_cache.warming) {
        status = "Loading wallpapers";
        detail = "Preparing images";
        data->status_visible = true;
    } else if (s_preview_failure ||
               s_state.error_code ==
                   APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE) {
        status = "Error";
        detail = "Animation unavailable";
        data->status_visible = true;
    } else if (
        !data->empty &&
        (s_local_image_error ||
         (s_state.carousel.total_count > 0U &&
          data->current_image == NULL))) {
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
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    return state->delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           state->carousel.total_count == 0U ||
           state->carousel.selected_item_id == 0U;
}

static bool delete_blocked_for(
    const app_ui_wallpaper_state_t *state)
{
    return state == NULL ||
           state->delete_state ==
               APP_UI_WALLPAPER_DELETE_PENDING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_PAIRING ||
           state->ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING ||
           state->carousel.total_count == 0U ||
           state->carousel.selected_item_id == 0U;
}

static bool state_sequence_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) > 0;
}

static bool state_sequence_at_or_after(
    uint32_t sequence, uint32_t baseline)
{
    return (int32_t)(sequence - baseline) >= 0;
}

static void deactivate_session(void)
{
    bool floor_valid = s_state_seen;
    uint32_t floor = s_state_sequence;
    if (s_deferred_state_valid &&
        (!floor_valid ||
         state_sequence_at_or_after(
             s_deferred_state.sequence, floor))) {
        floor = s_deferred_state.sequence;
        floor_valid = true;
    }
    s_session_active = false;
    s_session_sequence_floor = floor;
    s_session_sequence_floor_valid = floor_valid;
    s_reentry_requires_newer = floor_valid;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
}

static void apply_interaction_semantic_ack(
    const app_ui_msg_t *message)
{
    const app_ui_wallpaper_state_t *state =
        &message->payload.wallpaper;
    wallpaper_view_semantic_ack_t ack = {
        .state_sequence = message->sequence,
        .neighbor_direction = state->carousel.transition_direction,
        .delete_state = state->delete_state,
        .delete_blocked = delete_blocked_for(state),
        .transition_active =
            state->carousel.transition_active != 0U,
    };
    if (ack.transition_active) {
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index_from(
                state,
                state->carousel.transition_target_visible_index);
        const wallpaper_cache_entry_t *entry =
            target != NULL
                ? cache_find_ready(target->item_id)
                : NULL;
        const bool presented_matches =
            target != NULL &&
            s_presented_neighbor_id == target->item_id &&
            s_presented_neighbor_direction ==
                state->carousel.transition_direction;
        if (entry != NULL && entry->descriptor != NULL) {
            if (!presented_matches) {
                s_presented_neighbor_id = entry->item_id;
                s_presented_neighbor_direction =
                    state->carousel.transition_direction;
            }
            ack.neighbor_image = entry->descriptor;
            ack.neighbor_item_id = entry->item_id;
        } else {
            ack.neighbor_failed = true;
            clear_presented_neighbor();
        }
    } else if (s_presented_neighbor_id != 0U) {
        const wallpaper_cache_entry_t *presented =
            cache_find_ready(s_presented_neighbor_id);
        if (presented != NULL &&
            presented->descriptor != NULL) {
            ack.neighbor_image = presented->descriptor;
            ack.neighbor_item_id = presented->item_id;
            ack.neighbor_direction =
                s_presented_neighbor_direction;
        } else {
            ack.neighbor_failed = true;
            clear_presented_neighbor();
        }
    }
    wallpaper_view_apply_semantic_ack(&ack);
}

static bool swipe_begin(
    int8_t direction, wallpaper_view_neighbor_t *neighbor,
    void *context)
{
    (void)context;
    if (neighbor == NULL) {
        return false;
    }
    memset(neighbor, 0, sizeof(*neighbor));
    clear_presented_neighbor();
    const app_ui_wallpaper_state_t *authoritative =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (s_cache.warming ||
        authoritative->delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING ||
        (authoritative->carousel.transition_active != 0U &&
         authoritative->carousel.transition_direction == direction)) {
        return false;
    }
    if (s_state.delete_state ==
            APP_UI_WALLPAPER_DELETE_PENDING) {
        return false;
    }
    if (s_state.delete_state !=
        APP_UI_WALLPAPER_DELETE_CLOSED) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            effective_selected_item_id());
    }
    if (authoritative->carousel.total_count <= 1U) {
        return false;
    }
    const uint16_t focused =
        effective_focused_visible_index() <
                authoritative->carousel.total_count
            ? effective_focused_visible_index()
            : 0U;
    const uint16_t target_index =
        direction > 0
            ? (uint16_t)(
                  (focused + 1U) %
                  authoritative->carousel.total_count)
            : (uint16_t)(
                  (focused + authoritative->carousel.total_count - 1U) %
                  authoritative->carousel.total_count);
    const app_ui_wallpaper_item_t *target =
        resolve_visible_index_from(
            authoritative, target_index);
    const wallpaper_cache_entry_t *entry =
        target != NULL
            ? cache_find_ready(target->item_id)
            : NULL;
    if (entry == NULL || entry->descriptor == NULL) {
        return false;
    }
    if (!post_command(
        direction > 0
            ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
            : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
        0U)) {
        clear_presented_neighbor();
        return false;
    }
    s_presented_neighbor_id = entry->item_id;
    s_presented_neighbor_direction = direction;
    neighbor->image = entry->descriptor;
    neighbor->item_id = entry->item_id;
    neighbor->direction = direction;
    return true;
}

static void transition_complete(
    uint32_t item_id, void *context)
{
    (void)context;
    s_committed_select_pending_id = 0U;
    if (item_id != 0U &&
        post_command(APP_UI_CMD_WALLPAPER_SELECT, item_id)) {
        s_committed_select_pending_id = item_id;
    }
}

static void transition_cancel(
    uint32_t item_id, void *context)
{
    (void)context;
    s_committed_select_pending_id = 0U;
    if (item_id != 0U) {
        (void)post_command(
            APP_UI_CMD_WALLPAPER_SELECT, item_id);
    }
}

static bool delete_reveal(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (!delete_blocked() &&
        state->delete_state ==
            APP_UI_WALLPAPER_DELETE_CLOSED) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
            effective_selected_item_id());
    }
    return false;
}

static void delete_tap(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    if (delete_blocked()) {
        return;
    }
    if (state->delete_state ==
        APP_UI_WALLPAPER_DELETE_REVEALED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE_ARM,
            effective_selected_item_id());
    } else if (
        state->delete_state ==
        APP_UI_WALLPAPER_DELETE_ARMED) {
        post_command(
            APP_UI_CMD_WALLPAPER_DELETE,
            effective_selected_item_id());
    }
}

static bool delete_close(void *context)
{
    (void)context;
    const app_ui_wallpaper_state_t *state =
        s_deferred_state_valid
            ? &s_deferred_state.payload.wallpaper
            : &s_state;
    const uint32_t item_id = effective_selected_item_id();
    if (state->delete_state !=
            APP_UI_WALLPAPER_DELETE_PENDING &&
        item_id != 0U) {
        return post_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
            item_id);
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

static void interaction_complete(void *context)
{
    (void)context;
    const uint32_t committed_item_id =
        s_committed_select_pending_id;
    s_committed_select_pending_id = 0U;
    if (!s_deferred_state_valid) {
        return;
    }
    app_ui_msg_t deferred = s_deferred_state;
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    app_ui_wallpaper_state_t *state =
        &deferred.payload.wallpaper;
    const app_ui_wallpaper_item_t *target =
        state->carousel.transition_active != 0U
            ? resolve_visible_index_from(
                  state,
                  state->carousel.transition_target_visible_index)
            : NULL;
    if (committed_item_id != 0U && target != NULL &&
        target->item_id == committed_item_id) {
        const app_ui_wallpaper_slot_t old_previous =
            state->carousel.previous;
        const app_ui_wallpaper_slot_t old_current =
            state->carousel.current;
        const app_ui_wallpaper_slot_t old_next =
            state->carousel.next;
        if (state->carousel.transition_direction > 0) {
            state->carousel.previous = old_current;
            state->carousel.current = old_next;
            state->carousel.next =
                state->carousel.total_count == 2U
                    ? old_current : old_previous;
        } else {
            state->carousel.next = old_current;
            state->carousel.current = old_previous;
            state->carousel.previous =
                state->carousel.total_count == 2U
                    ? old_current : old_next;
        }
        state->carousel.selected_item_id = committed_item_id;
        state->carousel.selected_visible_index =
            state->carousel.current.visible_index;
        state->carousel.transition_direction = 0;
        state->carousel.transition_active = 0U;
        state->carousel.transition_target_item_id = committed_item_id;
        state->carousel.transition_target_visible_index =
            state->carousel.selected_visible_index;
    }
    apply_state_message(&deferred);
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
    .preview_request = preview_request,
    .preview_close = preview_close,
    .frame_draw_complete = preview_frame_draw_complete,
    .interaction_complete = interaction_complete,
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
        cache_find_ready(s_state.carousel.selected_item_id);
    const wallpaper_cache_entry_t *current_metadata =
        cache_find(s_state.carousel.selected_item_id);
    uint16_t focused_index =
        s_state.carousel.selected_visible_index;
    s_fallback_item_id = 0U;
    s_fallback_source_item_id = 0U;
    s_fallback_visible_index = 0U;
    if (current == NULL && !s_cache.warming &&
        current_metadata != NULL &&
        current_metadata->state == WALLPAPER_CACHE_FAILED) {
        const wallpaper_cache_entry_t *fallback =
            cache_find_fallback_ready(&focused_index);
        if (fallback != NULL) {
            current = fallback;
            current_metadata = fallback;
            s_fallback_item_id = fallback->item_id;
            s_fallback_source_item_id =
                s_state.carousel.selected_item_id;
            s_fallback_visible_index = focused_index;
            if (s_fallback_select_pending_id !=
                    fallback->item_id ||
                    s_fallback_select_pending_source_id !=
                    s_state.carousel.selected_item_id) {
                if (post_command(
                        APP_UI_CMD_WALLPAPER_SELECT,
                        fallback->item_id)) {
                    s_fallback_select_pending_id =
                        fallback->item_id;
                        s_fallback_select_pending_source_id =
                        s_state.carousel.selected_item_id;
                }
            }
        }
    } else if (current != NULL &&
               s_state.carousel.selected_item_id ==
                   s_fallback_select_pending_id) {
        s_fallback_select_pending_id = 0U;
        s_fallback_select_pending_source_id = 0U;
    }
    s_presented_current_item_id =
        current != NULL ? current->item_id : 0U;
    const wallpaper_cache_entry_t *neighbor = NULL;
    bool neighbor_failed = false;
    clear_presented_neighbor();
    if (s_state.carousel.transition_active != 0U) {
        const app_ui_wallpaper_item_t *target =
            resolve_visible_index(
                s_state.carousel.transition_target_visible_index);
        if (target != NULL) {
            const wallpaper_cache_entry_t *target_entry =
                cache_find(target->item_id);
            if (target_entry != NULL &&
                target_entry->state == WALLPAPER_CACHE_READY) {
                neighbor = target_entry;
                s_presented_neighbor_id = target_entry->item_id;
                s_presented_neighbor_direction =
                    s_state.carousel.transition_direction;
            } else if (
                target_entry != NULL &&
                target_entry->state ==
                    WALLPAPER_CACHE_FAILED) {
                neighbor_failed = true;
            }
        }
    }
    wallpaper_view_render_data_t data = {
        .presentation = WALLPAPER_PRESENTATION_MANAGEMENT,
        .current_image =
            current != NULL ? current->descriptor : NULL,
        .neighbor_image =
            neighbor != NULL ? neighbor->descriptor : NULL,
        .current_item_id =
            current != NULL ? current->item_id : 0U,
        .neighbor_item_id = s_presented_neighbor_id,
        .state_sequence = s_state_sequence,
        .focused_index = focused_index,
        .total_count = s_state.carousel.total_count,
        .neighbor_direction = s_presented_neighbor_direction,
        .delete_state = s_state.delete_state,
        .empty =
            s_state.carousel.total_count == 0U ||
            (!s_cache.warming &&
             cache_all_visible_items_failed()),
        .delete_blocked = delete_blocked(),
        .transition_active =
            s_state.carousel.transition_active != 0U,
        .neighbor_failed = neighbor_failed,
        .cache_loading = s_cache.warming,
        .mode = s_preview_active
                    ? WALLPAPER_VIEW_MODE_PREVIEW
                    : WALLPAPER_VIEW_MODE_GALLERY,
    };
    data.input_enabled =
        !s_cache.warming &&
        (s_state.carousel.total_count == 0U || current != NULL);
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
    if (!s_runtime.initialized) {
        (void)wallpaper_runtime_init(&s_runtime, NULL);
    }
    s_runtime.management_warm_scheduler = true;
    cancel_cache_warm();
    preview_stop();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
    memset(&s_state, 0, sizeof(s_state));
    s_cache.generation = 1U;
    reset_fallback_selection();
    s_state_sequence = 0U;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    s_deferred_state_valid = false;
    s_session_active = true;
    s_state_seen = false;
    s_reentry_requires_newer = false;
    s_session_sequence_floor_valid = false;
    s_session_sequence_floor = 0U;
    s_exit_dispatched = false;
    s_local_image_error = false;
    s_preview_failure = false;
    s_preview_stop_posted = false;
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_face = lv_obj_create(screen);
    if (s_face == NULL) {
        return;
    }
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, 0, 0);
    lv_obj_set_style_clip_corner(s_face, false, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x0A1020), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
}

void wallpaper_controller_destroy(void)
{
    cancel_cache_warm();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
    reset_fallback_selection();
    s_face = NULL;
    s_rendered = false;
}

void wallpaper_controller_enter(void)
{
    if (s_radio_requested) {
        cancel_radio_stop_retry();
    }
    if (!s_session_active) {
        s_session_active = true;
        s_reentry_requires_newer =
            s_session_sequence_floor_valid;
    }
    post_command(APP_UI_CMD_WALLPAPER_CATALOG_REQUEST, 0U);
    post_command(APP_UI_CMD_OPEN_APP, 0U);
    if (!s_radio_requested &&
        post_command(APP_UI_CMD_WALLPAPER_RADIO_START, 0U)) {
        s_radio_requested = true;
        cancel_radio_stop_retry();
    }
}

void wallpaper_controller_leave(void)
{
    deactivate_session();
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    preview_stop();
    if (s_radio_requested) {
        (void)post_radio_stop();
    }
    post_command(APP_UI_CMD_CLOSE_APP, 0U);
    cancel_cache_warm();
    clean_view();
    ++s_cache.generation;
    cache_release_all();
    reset_fallback_selection();
    s_rendered = false;
}

static void apply_state_message(const app_ui_msg_t *message)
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
    s_state_seen = true;
    if (next.exit_requested != 0U || next.page == 0U) {
        const esp_err_t pop_result = s_exit_dispatched
            ? ESP_ERR_INVALID_STATE
            : lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT);
        const bool navigated = pop_result == ESP_OK ||
            (pop_result == ESP_ERR_NOT_FOUND &&
             lv_lib_pm_goto_root_ex(
                 "home", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
        if (!s_exit_dispatched && navigated) {
            cancel_cache_warm();
            preview_stop();
            clean_view();
            ++s_cache.generation;
            cache_release_all();
            reset_fallback_selection();
            s_rendered = false;
            s_exit_dispatched = true;
            deactivate_session();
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
    if (rebind_active_for(&s_state) && s_preview_active) {
        preview_stop();
    }
    const app_ui_wallpaper_item_t *active_preview_item =
        preview_item();
    if (s_preview_active &&
        (s_state.carousel.selected_item_id != s_preview_item_id ||
         active_preview_item == NULL ||
         active_preview_item->media_kind !=
             APP_UI_WALLPAPER_MEDIA_ANIMATION)) {
        preview_stop();
    }
    if (preview_permission_matches_current() &&
        (s_state.playback_permission ==
             APP_UI_WALLPAPER_PLAYBACK_DENIED ||
         s_state.error_code ==
             APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE)) {
        s_preview_failure = true;
        preview_stop();
    }
    maybe_start_preview();
    if (content_changed) {
        const bool identities_changed =
            cache_reconcile_desired(&s_state);
        if (identities_changed) {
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
    /* Keep the shared runtime as the authoritative typed-message ingress.
       The legacy management renderer above still schedules warm work, while
       runtime reconciliation observes the same cache entries and therefore
       cannot create a second materialization. */
    wallpaper_runtime_state(&s_runtime, message);
}

void wallpaper_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL ||
        message->type != APP_UI_STATE_WALLPAPER) {
        return;
    }
    if (!s_session_active) {
        return;
    }
    if (s_reentry_requires_newer) {
        if (!state_sequence_after(
                message->sequence,
                s_session_sequence_floor)) {
            return;
        }
        s_reentry_requires_newer = false;
    }
    const uint32_t sequence_baseline =
        s_deferred_state_valid
            ? s_deferred_state.sequence
            : s_state_sequence;
    if (s_state_seen &&
        !state_sequence_at_or_after(
            message->sequence, sequence_baseline)) {
        return;
    }
    const app_ui_wallpaper_state_t *next =
        &message->payload.wallpaper;
    if (wallpaper_view_interaction_active() &&
        next->exit_requested == 0U && next->page != 0U) {
        const uint32_t baseline =
            s_deferred_state_valid
                ? s_deferred_state.sequence
                : s_state_sequence;
        if (!state_sequence_at_or_after(
                message->sequence, baseline)) {
            return;
        }
        if (!s_deferred_state_valid ||
            state_sequence_after(
                message->sequence,
                s_deferred_state.sequence) ||
            message->sequence == s_deferred_state.sequence) {
            s_deferred_state = *message;
            s_deferred_state_valid = true;
        }
        apply_interaction_semantic_ack(message);
        return;
    }
    s_deferred_state_valid = false;
    memset(&s_deferred_state, 0, sizeof(s_deferred_state));
    apply_state_message(message);
}

bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return wallpaper_view_render_icon(parent);
}
