#include "wallpaper_runtime.h"

#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_animation.h"
#include "lv_lib_pm.h"
#include "wallpaper_asset_registry.h"

#define WALLPAPER_RUNTIME_WARM_DELAY_MS 20U
#define WALLPAPER_RUNTIME_PREVIEW_FRAME_DELAY_MS 16U
#define WALLPAPER_RUNTIME_PREVIEW_RETIRE_DELAY_MS 20U

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#else
extern uint64_t wallpaper_runtime_host_now_us(void);
#endif

static wallpaper_runtime_t s_shared_runtime;

static void apply_state_now(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message);
static bool schedule_warm(wallpaper_runtime_t *runtime);
static void preview_reconcile_state(wallpaper_runtime_t *runtime);
static void update_fallback(wallpaper_runtime_t *runtime);
static void retry_failed(wallpaper_runtime_t *runtime);
static bool schedule_fallback_retry(wallpaper_runtime_t *runtime);

static void settle_cancelled_slide(wallpaper_runtime_t *runtime)
{
    runtime->slide_active = false;
    runtime->slide_visual_committed = false;
    if (runtime->state_reconcile_pending) {
        apply_state_now(runtime, &runtime->accepted_state);
    }
}

static void release_frame_now(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime->ports.release_frame != NULL) {
        runtime->ports.release_frame(
            slot, sequence, runtime->ports.context);
    } else if (runtime->animation_player != NULL) {
        bsp_wallpaper_animation_release_frame(
            runtime->animation_player, slot, sequence);
    }
}

static void surface_frame_retired(
    uint8_t slot, uint32_t sequence, void *context)
{
    wallpaper_runtime_t *runtime = context;
    if (runtime != NULL && runtime->initialized) {
        wallpaper_runtime_preview_frame_draw_complete(
            runtime, slot, sequence);
    }
}

static void surface_slide_complete(int8_t direction, void *context)
{
    (void)direction;
    wallpaper_runtime_t *runtime = context;
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    runtime->slide_active = false;
    runtime->slide_visual_committed = true;
    if (runtime->state_reconcile_pending) {
        const app_ui_wallpaper_state_t *state =
            &runtime->accepted_state.payload.wallpaper;
        const bool matching_transition =
            runtime->pending_item_id != 0U &&
            state->carousel.selected_item_id != runtime->pending_item_id &&
            state->carousel.transition_active != 0U &&
            state->carousel.transition_direction ==
                runtime->pending_direction &&
            state->carousel.transition_target_item_id ==
                runtime->pending_item_id;
        if (matching_transition) {
            return;
        }
        runtime->slide_visual_committed = false;
        apply_state_now(runtime, &runtime->accepted_state);
    }
}

static bool sequence_before(uint32_t candidate, uint32_t baseline)
{
    return candidate != baseline &&
           (uint32_t)(candidate - baseline) >= 0x80000000U;
}

static bool sequence_after(uint32_t candidate, uint32_t baseline)
{
    return candidate != baseline &&
           !sequence_before(candidate, baseline);
}

static const app_ui_wallpaper_slot_t *slot_at(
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

static bool bounded_state(const app_ui_wallpaper_state_t *state)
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

static const app_ui_wallpaper_item_t *desired_at(
    const app_ui_wallpaper_state_t *state, uint8_t desired_index)
{
    static const uint8_t order[WALLPAPER_RUNTIME_CACHE_SLOTS] = {
        1U, 0U, 2U};
    uint32_t seen[WALLPAPER_RUNTIME_CACHE_SLOTS] = {0};
    uint8_t count = 0U;
    for (uint8_t cursor = 0U;
         cursor < WALLPAPER_RUNTIME_CACHE_SLOTS; ++cursor) {
        const app_ui_wallpaper_slot_t *slot =
            slot_at(state, order[cursor]);
        if (slot == NULL || slot->valid == 0U ||
            slot->item.available == 0U ||
            slot->item.item_id == 0U) {
            continue;
        }
        bool duplicate = false;
        for (uint8_t prior = 0U; prior < count; ++prior) {
            duplicate = duplicate ||
                seen[prior] == slot->item.item_id;
        }
        if (duplicate) {
            continue;
        }
        if (count == desired_index) {
            return &slot->item;
        }
        seen[count++] = slot->item.item_id;
    }
    return NULL;
}

static wallpaper_cache_entry_t *find_entry(
    wallpaper_runtime_t *runtime, uint32_t item_id)
{
    if (runtime == NULL || item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        if (runtime->image_cache.entries[index].item_id == item_id) {
            return &runtime->image_cache.entries[index];
        }
    }
    return NULL;
}

static const wallpaper_cache_entry_t *find_entry_const(
    const wallpaper_runtime_t *runtime, uint32_t item_id)
{
    if (runtime == NULL || item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        if (entry->item_id == item_id) {
            return entry;
        }
    }
    return NULL;
}

static const wallpaper_cache_entry_t *find_ready(
    const wallpaper_runtime_t *runtime, uint32_t item_id)
{
    if (runtime == NULL || item_id == 0U) {
        return NULL;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        if (entry->item_id == 0U) {
            continue;
        }
        if (entry->item_id == item_id &&
            entry->state == WALLPAPER_CACHE_READY) {
            return entry;
        }
    }
    return NULL;
}

static bool identity_matches(
    const wallpaper_cache_entry_t *entry,
    const app_ui_wallpaper_item_t *item)
{
    if (entry == NULL || item == NULL || entry->item_id == 0U ||
        entry->item_id != item->item_id ||
        entry->custom !=
            (item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM) ||
        entry->media_kind != item->media_kind) {
        return false;
    }
    return !entry->custom ||
        strncmp(entry->blob_key, item->blob_key,
                sizeof(entry->blob_key)) == 0;
}

static void release_entry(
    wallpaper_runtime_t *runtime, wallpaper_cache_entry_t *entry)
{
    if (runtime == NULL || entry == NULL) {
        return;
    }
    if (entry->custom && bsp_wallpaper_image_is_loaded(&entry->image)) {
        runtime->ports.release_image(
            &entry->image, runtime->ports.context);
    }
    memset(entry, 0, sizeof(*entry));
}

static void release_all(wallpaper_runtime_t *runtime)
{
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        release_entry(runtime, &runtime->image_cache.entries[index]);
    }
    memset(runtime->image_cache.desired_item_ids, 0,
           sizeof(runtime->image_cache.desired_item_ids));
    runtime->image_cache.desired_count = 0U;
}

static bool is_desired(
    const uint32_t *desired, uint8_t count, uint32_t item_id)
{
    for (uint8_t index = 0U; index < count; ++index) {
        if (desired[index] == item_id) {
            return true;
        }
    }
    return false;
}

static wallpaper_cache_entry_t *empty_entry(
    wallpaper_runtime_t *runtime)
{
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        if (runtime->image_cache.entries[index].item_id == 0U) {
            return &runtime->image_cache.entries[index];
        }
    }
    return NULL;
}

static void materialize_entry(
    wallpaper_runtime_t *runtime, wallpaper_cache_entry_t *entry,
    const app_ui_wallpaper_item_t *item)
{
    entry->item_id = item->item_id;
    entry->attempt_sequence = runtime->state_sequence;
    entry->custom = item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM;
    entry->media_kind = item->media_kind;
    (void)snprintf(entry->name, sizeof(entry->name), "%s",
                   item->name[0] != '\0' ? item->name : "Wallpaper");
    (void)snprintf(entry->blob_key, sizeof(entry->blob_key), "%s",
                   item->blob_key);
    entry->state = WALLPAPER_CACHE_LOADING;
    if (!entry->custom) {
        entry->descriptor = runtime->ports.resolve_builtin(
            item->blob_key, runtime->ports.context);
        entry->state = entry->descriptor != NULL
            ? WALLPAPER_CACHE_READY : WALLPAPER_CACHE_FAILED;
        return;
    }
    if (runtime->ports.materialize(
            item, &entry->image, runtime->ports.context) == ESP_OK &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        entry->descriptor = &entry->image.descriptor;
        entry->state = WALLPAPER_CACHE_READY;
        return;
    }
    if (bsp_wallpaper_image_is_loaded(&entry->image)) {
        runtime->ports.release_image(
            &entry->image, runtime->ports.context);
    }
    entry->descriptor = NULL;
    entry->state = WALLPAPER_CACHE_FAILED;
}

static void refresh_surface(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || runtime->surface == NULL) {
        return;
    }
    const wallpaper_cache_entry_t *current = find_ready(
        runtime, runtime->state.carousel.selected_item_id);
    uint32_t incoming_id = runtime->pending_item_id;
    int8_t direction = runtime->pending_direction;
    if (incoming_id == 0U) {
        const app_ui_wallpaper_slot_t *next =
            &runtime->state.carousel.next;
        incoming_id = next->valid != 0U
            ? next->item.item_id : 0U;
        direction = incoming_id != 0U ? 1 : 0;
    }
    const wallpaper_cache_entry_t *incoming =
        find_ready(runtime, incoming_id);
    const wallpaper_surface_render_t render = {
        .current = current != NULL ? current->descriptor : NULL,
        .incoming = incoming != NULL ? incoming->descriptor : NULL,
        .incoming_direction = incoming != NULL ? direction : 0,
    };
    (void)wallpaper_surface_render(runtime->surface, &render);
}

static void clear_pending(wallpaper_runtime_t *runtime)
{
    runtime->pending_item_id = 0U;
    runtime->cancel_item_id = 0U;
    runtime->cancel_started_sequence = 0U;
    runtime->pending_direction = 0;
    runtime->pending_started_ms = 0U;
    runtime->transaction_phase = WALLPAPER_TRANSACTION_IDLE;
    runtime->management_visual_committed = false;
}

static void expire_pending(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || runtime->pending_item_id == 0U ||
        runtime->transaction_phase !=
            WALLPAPER_TRANSACTION_MOVE_PENDING) {
        return;
    }
    const uint64_t elapsed =
        runtime->ports.now_ms(runtime->ports.context) -
        runtime->pending_started_ms;
    if (elapsed < WALLPAPER_RUNTIME_ACK_TIMEOUT_MS) {
        return;
    }
    clear_pending(runtime);
    if (runtime->presentation == WALLPAPER_PRESENTATION_MANAGEMENT &&
        runtime->fallback_item_id != 0U &&
        !runtime->fallback_select_posted) {
        (void)schedule_fallback_retry(runtime);
    }
    refresh_surface(runtime);
}

static bool state_desires_item(
    const app_ui_wallpaper_state_t *state, uint32_t item_id)
{
    if (item_id == 0U || !bounded_state(state)) {
        return false;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_item_t *item = desired_at(state, index);
        if (item == NULL) {
            return false;
        }
        if (item->item_id == item_id) {
            return true;
        }
    }
    return false;
}

static bool post_select(
    wallpaper_runtime_t *runtime, uint32_t item_id)
{
    if (item_id == 0U) {
        return false;
    }
    ++runtime->command_sequence;
    if (runtime->command_sequence == 0U) {
        ++runtime->command_sequence;
    }
    return runtime->ports.post_command(
        APP_UI_CMD_WALLPAPER_SELECT, item_id,
        runtime->command_sequence, runtime->ports.context);
}

static void accept_pending_state(
    wallpaper_runtime_t *runtime,
    const app_ui_wallpaper_state_t *state)
{
    if (runtime->pending_item_id == 0U) {
        if (runtime->transaction_phase !=
                WALLPAPER_TRANSACTION_CANCEL_PENDING &&
            runtime->transaction_phase !=
                WALLPAPER_TRANSACTION_CANCEL_POSTED) {
            return;
        }
    }
    const bool cancellation_terminal =
        state->carousel.transition_active == 0U &&
        sequence_after(runtime->state_sequence,
                       runtime->cancel_started_sequence) &&
        (state->carousel.selected_item_id == runtime->cancel_item_id ||
         (bounded_state(state) &&
          !state_desires_item(state, runtime->cancel_item_id)));
    if (runtime->transaction_phase ==
            WALLPAPER_TRANSACTION_CANCEL_PENDING) {
        if (cancellation_terminal) {
            clear_pending(runtime);
        } else if (post_select(runtime, runtime->cancel_item_id)) {
            runtime->transaction_phase =
                WALLPAPER_TRANSACTION_CANCEL_POSTED;
        }
        return;
    }
    if (runtime->transaction_phase ==
            WALLPAPER_TRANSACTION_CANCEL_POSTED) {
        if (cancellation_terminal) {
            clear_pending(runtime);
        }
        return;
    }
    if (state->carousel.selected_item_id == runtime->pending_item_id ||
        !state_desires_item(state, runtime->pending_item_id)) {
        clear_pending(runtime);
        return;
    }
    if ((runtime->transaction_phase ==
             WALLPAPER_TRANSACTION_ACKNOWLEDGED ||
         runtime->transaction_phase ==
             WALLPAPER_TRANSACTION_SELECT_POSTED) &&
        state->carousel.transition_active == 0U) {
        clear_pending(runtime);
        return;
    }
    if ((runtime->transaction_phase !=
             WALLPAPER_TRANSACTION_MOVE_PENDING &&
         runtime->transaction_phase !=
             WALLPAPER_TRANSACTION_ACKNOWLEDGED) ||
        state->carousel.transition_active == 0U ||
        state->carousel.transition_direction !=
            runtime->pending_direction ||
        state->carousel.transition_target_item_id !=
            runtime->pending_item_id) {
        return;
    }
    runtime->transaction_phase = WALLPAPER_TRANSACTION_ACKNOWLEDGED;
    if (post_select(runtime, runtime->pending_item_id)) {
        runtime->transaction_phase =
            WALLPAPER_TRANSACTION_SELECT_POSTED;
    }
}

static void prepare_entry(
    wallpaper_runtime_t *runtime, wallpaper_cache_entry_t *entry,
    const app_ui_wallpaper_item_t *item)
{
    entry->item_id = item->item_id;
    entry->attempt_sequence = runtime->state_sequence;
    entry->custom = item->kind == APP_UI_WALLPAPER_ITEM_CUSTOM;
    entry->media_kind = item->media_kind;
    (void)snprintf(entry->name, sizeof(entry->name), "%s",
                   item->name[0] != '\0' ? item->name : "Wallpaper");
    (void)snprintf(entry->blob_key, sizeof(entry->blob_key), "%s",
                   item->blob_key);
    if (entry->custom) {
        entry->state = WALLPAPER_CACHE_EMPTY;
        return;
    }
    entry->descriptor = runtime->ports.resolve_builtin(
        item->blob_key, runtime->ports.context);
    entry->state = entry->descriptor != NULL
        ? WALLPAPER_CACHE_READY : WALLPAPER_CACHE_FAILED;
}

static void update_cache_status(wallpaper_runtime_t *runtime)
{
    runtime->image_cache.warming = false;
    runtime->image_cache.any_failed = false;
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        if (entry->item_id == 0U) {
            continue;
        }
        if (entry->state == WALLPAPER_CACHE_EMPTY ||
            entry->state == WALLPAPER_CACHE_LOADING) {
            runtime->image_cache.warming = true;
        } else if (entry->state == WALLPAPER_CACHE_FAILED) {
            runtime->image_cache.any_failed = true;
        }
    }
    runtime->local_image_error =
        !bounded_state(&runtime->state) ||
        runtime->image_cache.any_failed;
    update_fallback(runtime);
}

static const app_ui_wallpaper_slot_t *slot_for_visible_index(
    const app_ui_wallpaper_state_t *state, uint16_t visible_index)
{
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_slot_t *slot = slot_at(state, index);
        if (slot != NULL && slot->valid != 0U &&
            slot->item.available != 0U &&
            slot->visible_index == visible_index) {
            return slot;
        }
    }
    return NULL;
}

static void clear_fallback(wallpaper_runtime_t *runtime)
{
    if (runtime->fallback_retry_timer != NULL) {
        lv_timer_del(runtime->fallback_retry_timer);
        runtime->fallback_retry_timer = NULL;
    }
    runtime->fallback_item_id = 0U;
    runtime->fallback_source_item_id = 0U;
    runtime->fallback_visible_index = 0U;
    runtime->fallback_select_posted = false;
}

static void fallback_retry_timer_cb(lv_timer_t *timer)
{
    wallpaper_runtime_t *runtime = lv_timer_get_user_data(timer);
    if (runtime == NULL || timer != runtime->fallback_retry_timer) {
        lv_timer_del(timer);
        return;
    }
    runtime->fallback_retry_timer = NULL;
    lv_timer_del(timer);
    if (!runtime->initialized ||
        runtime->presentation != WALLPAPER_PRESENTATION_MANAGEMENT ||
        runtime->transaction_phase != WALLPAPER_TRANSACTION_IDLE ||
        runtime->state.carousel.transition_active != 0U ||
        runtime->fallback_item_id == 0U ||
        runtime->fallback_select_posted) {
        return;
    }
    runtime->fallback_select_posted = post_select(
        runtime, runtime->fallback_item_id);
    if (!runtime->fallback_select_posted) {
        (void)schedule_fallback_retry(runtime);
    }
}

static bool schedule_fallback_retry(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || runtime->fallback_retry_timer != NULL ||
        runtime->state.carousel.transition_active != 0U ||
        runtime->fallback_item_id == 0U ||
        runtime->fallback_select_posted) {
        return false;
    }
    runtime->fallback_retry_timer = lv_timer_create(
        fallback_retry_timer_cb,
        WALLPAPER_RUNTIME_WARM_DELAY_MS, runtime);
    if (runtime->fallback_retry_timer == NULL) {
        return false;
    }
    lv_timer_set_repeat_count(runtime->fallback_retry_timer, 1);
    return true;
}

static void update_fallback(wallpaper_runtime_t *runtime)
{
    const uint32_t selected =
        runtime->state.carousel.selected_item_id;
    const wallpaper_cache_entry_t *current = find_entry(
        runtime, selected);
    if (selected == runtime->fallback_item_id ||
        current == NULL || current->state != WALLPAPER_CACHE_FAILED ||
        runtime->image_cache.warming ||
        runtime->state.carousel.total_count <= 1U) {
        clear_fallback(runtime);
        return;
    }
    const app_ui_wallpaper_slot_t *candidates[2] = {
        &runtime->state.carousel.next,
        &runtime->state.carousel.previous,
    };
    const app_ui_wallpaper_slot_t *fallback_slot = NULL;
    const wallpaper_cache_entry_t *fallback = NULL;
    for (uint8_t index = 0U; index < 2U; ++index) {
        const app_ui_wallpaper_slot_t *slot = candidates[index];
        fallback = slot->valid != 0U
            ? find_ready(runtime, slot->item.item_id) : NULL;
        if (fallback != NULL) {
            fallback_slot = slot;
            break;
        }
    }
    if (fallback == NULL || fallback_slot == NULL) {
        clear_fallback(runtime);
        return;
    }
    const bool changed =
        runtime->fallback_item_id != fallback->item_id ||
        runtime->fallback_source_item_id != selected;
    runtime->fallback_item_id = fallback->item_id;
    runtime->fallback_source_item_id = selected;
    runtime->fallback_visible_index = fallback_slot->visible_index;
    if (changed) {
        runtime->fallback_select_posted = false;
    }
    if (runtime->presentation == WALLPAPER_PRESENTATION_MANAGEMENT &&
        runtime->transaction_phase == WALLPAPER_TRANSACTION_IDLE &&
        runtime->state.carousel.transition_active == 0U &&
        !runtime->fallback_select_posted &&
        runtime->fallback_retry_timer == NULL) {
        runtime->fallback_select_posted = post_select(
            runtime, runtime->fallback_item_id);
        if (!runtime->fallback_select_posted) {
            (void)schedule_fallback_retry(runtime);
        }
    }
}

static void fail_unscheduled_warm(wallpaper_runtime_t *runtime)
{
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        if (entry->custom && entry->state == WALLPAPER_CACHE_EMPTY) {
            entry->state = WALLPAPER_CACHE_FAILED;
        }
    }
    update_cache_status(runtime);
}

static void reconcile(wallpaper_runtime_t *runtime)
{
    uint32_t desired[WALLPAPER_RUNTIME_CACHE_SLOTS] = {0};
    uint8_t desired_count = 0U;
    if (bounded_state(&runtime->state)) {
        while (desired_count < WALLPAPER_RUNTIME_CACHE_SLOTS) {
            const app_ui_wallpaper_item_t *item = desired_at(
                &runtime->state, desired_count);
            if (item == NULL) {
                break;
            }
            desired[desired_count++] = item->item_id;
        }
    }

    bool changed = desired_count != runtime->image_cache.desired_count ||
        memcmp(desired, runtime->image_cache.desired_item_ids,
               sizeof(desired)) != 0;
    for (uint8_t index = 0U; index < desired_count; ++index) {
        const app_ui_wallpaper_item_t *item =
            desired_at(&runtime->state, index);
        if (!identity_matches(find_entry(runtime, desired[index]), item)) {
            changed = true;
        }
    }
    if (changed) {
        if (runtime->cache_warm_timer != NULL) {
            lv_timer_del(runtime->cache_warm_timer);
            runtime->cache_warm_timer = NULL;
        }
        runtime->image_cache.warm_scheduled = false;
        ++runtime->image_cache.generation;
        if (runtime->image_cache.generation == 0U) {
            ++runtime->image_cache.generation;
        }
    }

    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        wallpaper_cache_entry_t *entry = &runtime->image_cache.entries[index];
        if (entry->item_id != 0U &&
            !is_desired(desired, desired_count, entry->item_id)) {
            release_entry(runtime, entry);
        }
    }

    memcpy(runtime->image_cache.desired_item_ids, desired, sizeof(desired));
    runtime->image_cache.desired_count = desired_count;
    for (uint8_t index = 0U; index < desired_count; ++index) {
        const app_ui_wallpaper_item_t *item =
            desired_at(&runtime->state, index);
        wallpaper_cache_entry_t *entry =
            find_entry(runtime, desired[index]);
        if (identity_matches(entry, item)) {
            if (entry->state == WALLPAPER_CACHE_FAILED &&
                (!runtime->ports.paced_materialization ||
                 runtime->presentation ==
                     WALLPAPER_PRESENTATION_BROWSE) &&
                entry->attempt_sequence != runtime->state_sequence) {
                release_entry(runtime, entry);
            } else {
                continue;
            }
        } else if (entry != NULL) {
            release_entry(runtime, entry);
        }
        entry = empty_entry(runtime);
        if (entry != NULL && item != NULL) {
            if (runtime->ports.paced_materialization) {
                prepare_entry(runtime, entry, item);
            } else {
                materialize_entry(runtime, entry, item);
            }
        }
    }
    runtime->image_cache.warm_cursor = 0U;
    update_cache_status(runtime);
    if (runtime->ports.paced_materialization &&
        runtime->image_cache.warming &&
        !runtime->image_cache.warm_scheduled &&
        !schedule_warm(runtime)) {
        fail_unscheduled_warm(runtime);
    }
}

static esp_err_t default_materialize(
    const app_ui_wallpaper_item_t *item,
    bsp_wallpaper_image_t *image, void *context)
{
    (void)context;
    return item->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
        ? bsp_wallpaper_animation_cover_load(item->blob_key, image)
        : bsp_wallpaper_image_load_rgb565(item->blob_key, image);
}

static void default_release(
    bsp_wallpaper_image_t *image, void *context)
{
    (void)context;
    bsp_wallpaper_image_release(image);
}

static const lv_image_dsc_t *default_builtin(
    const char *blob_key, void *context)
{
    (void)context;
    return wallpaper_asset_registry_find(blob_key);
}

static bool default_post(
    app_ui_command_type_t type, uint32_t item_id,
    uint32_t sequence, void *context)
{
    (void)context;
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.sequence = sequence;
    command.payload.wallpaper_item.item_id = item_id;
    return app_ui_command_post(&command) == ESP_OK;
}

static uint64_t default_now_ms(void *context)
{
    (void)context;
#ifdef ESP_PLATFORM
    return (uint64_t)esp_timer_get_time() / 1000U;
#else
    return 0U;
#endif
}

static uint64_t default_now_us(void *context)
{
    (void)context;
#ifdef ESP_PLATFORM
    return (uint64_t)esp_timer_get_time();
#else
    return wallpaper_runtime_host_now_us();
#endif
}

static void default_release_frame(
    uint8_t slot, uint32_t sequence, void *context)
{
    wallpaper_runtime_t *runtime = context;
    if (runtime != NULL && runtime->animation_player != NULL) {
        bsp_wallpaper_animation_release_frame(
            runtime->animation_player, slot, sequence);
    }
}

static void notify_cache_observer(wallpaper_runtime_t *runtime)
{
    if (runtime->cache_observer != NULL) {
        runtime->cache_observer(runtime->cache_observer_context);
    }
}

static void warm_step(wallpaper_runtime_t *runtime)
{
    runtime->image_cache.warm_scheduled = false;
    if (!runtime->image_cache.warming) {
        return;
    }
    if (lv_lib_pm_transition_active()) {
        if (!schedule_warm(runtime)) {
            fail_unscheduled_warm(runtime);
            notify_cache_observer(runtime);
        }
        return;
    }
    wallpaper_cache_entry_t *entry = NULL;
    const app_ui_wallpaper_item_t *item = NULL;
    while (runtime->image_cache.warm_cursor <
           runtime->image_cache.desired_count) {
        const uint8_t cursor = runtime->image_cache.warm_cursor++;
        item = desired_at(&runtime->state, cursor);
        entry = item != NULL ? find_entry(runtime, item->item_id) : NULL;
        if (entry != NULL && entry->custom &&
            entry->state == WALLPAPER_CACHE_EMPTY) {
            break;
        }
        entry = NULL;
        item = NULL;
    }
    if (entry != NULL && item != NULL) {
        materialize_entry(runtime, entry, item);
    }
    update_cache_status(runtime);
    refresh_surface(runtime);
    notify_cache_observer(runtime);
    if (runtime->image_cache.warming && !schedule_warm(runtime)) {
        fail_unscheduled_warm(runtime);
        refresh_surface(runtime);
        notify_cache_observer(runtime);
    }
}

static void warm_timer_cb(lv_timer_t *timer)
{
    wallpaper_runtime_t *runtime = lv_timer_get_user_data(timer);
    if (runtime == NULL || timer != runtime->cache_warm_timer) {
        lv_timer_del(timer);
        return;
    }
    runtime->cache_warm_timer = NULL;
    lv_timer_del(timer);
    if (runtime->cache_warm_timer_generation !=
        runtime->image_cache.generation) {
        runtime->image_cache.warm_scheduled = false;
        return;
    }
    warm_step(runtime);
}

static bool schedule_warm(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->image_cache.warming ||
        runtime->image_cache.warm_scheduled ||
        runtime->cache_warm_timer != NULL) {
        return false;
    }
    runtime->cache_warm_timer_generation =
        runtime->image_cache.generation;
    runtime->cache_warm_timer = lv_timer_create(
        warm_timer_cb, WALLPAPER_RUNTIME_WARM_DELAY_MS, runtime);
    if (runtime->cache_warm_timer == NULL) {
        return false;
    }
    lv_timer_set_repeat_count(runtime->cache_warm_timer, 1);
    runtime->image_cache.warm_scheduled = true;
    return true;
}

static const app_ui_wallpaper_item_t *preview_item(
    const wallpaper_runtime_t *runtime, uint32_t item_id)
{
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_item_t *item =
            desired_at(&runtime->state, index);
        if (item != NULL && item->item_id == item_id) {
            return item;
        }
    }
    return NULL;
}

static bool post_playback_command(
    wallpaper_runtime_t *runtime,
    app_ui_command_type_t type, uint32_t item_id)
{
    ++runtime->playback_command_sequence;
    if (runtime->playback_command_sequence == 0U) {
        ++runtime->playback_command_sequence;
    }
    if (!runtime->ports.post_command(
            type, item_id, runtime->playback_command_sequence,
            runtime->ports.context)) {
        return false;
    }
    if (type == APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
        runtime->preview_request_sequence =
            runtime->playback_command_sequence;
    }
    return true;
}

static void cancel_preview_poll(wallpaper_runtime_t *runtime)
{
    if (runtime->preview_timer != NULL) {
        lv_timer_del(runtime->preview_timer);
        runtime->preview_timer = NULL;
    }
}

static bool preview_destroy_if_stopped(wallpaper_runtime_t *runtime)
{
    if (runtime->animation_player == NULL ||
        runtime->preview_destroy_requested ||
        runtime->preview_frame_token_count != 0U ||
        !bsp_wallpaper_animation_take_stopped(
            runtime->animation_player, NULL)) {
        return false;
    }
    bsp_wallpaper_animation_destroy(runtime->animation_player);
    runtime->animation_player = NULL;
    return true;
}

static void preview_handoff_destroy(wallpaper_runtime_t *runtime)
{
    if (runtime->animation_player == NULL ||
        runtime->preview_destroy_requested) {
        return;
    }
    bsp_wallpaper_animation_request_stop(runtime->animation_player);
    bsp_wallpaper_animation_destroy(runtime->animation_player);
    if (runtime->preview_frame_token_count == 0U) {
        runtime->animation_player = NULL;
    } else {
        runtime->preview_destroy_requested = true;
    }
}

static bool preview_post_pending_stop(wallpaper_runtime_t *runtime)
{
    if (runtime->preview_stop_item_id == 0U) {
        return true;
    }
    if (!post_playback_command(
            runtime, APP_UI_CMD_WALLPAPER_PLAYBACK_STOP,
            runtime->preview_stop_item_id)) {
        return false;
    }
    runtime->preview_stop_item_id = 0U;
    runtime->preview_stop_posted = true;
    return true;
}

static bool preview_retirement_complete(
    const wallpaper_runtime_t *runtime)
{
    return runtime->animation_player == NULL &&
           runtime->preview_stop_item_id == 0U;
}

static void cancel_preview_retirement(wallpaper_runtime_t *runtime)
{
    if (runtime->preview_retire_timer != NULL) {
        lv_timer_del(runtime->preview_retire_timer);
        runtime->preview_retire_timer = NULL;
    }
}

static void preview_retire_timer_cb(lv_timer_t *timer)
{
    wallpaper_runtime_t *runtime = lv_timer_get_user_data(timer);
    if (runtime == NULL || timer != runtime->preview_retire_timer) {
        return;
    }
    (void)preview_post_pending_stop(runtime);
    (void)preview_destroy_if_stopped(runtime);
    if (preview_retirement_complete(runtime)) {
        runtime->preview_retire_timer = NULL;
        lv_timer_del(timer);
        notify_cache_observer(runtime);
    }
}

void wallpaper_runtime_preview_stop(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    cancel_preview_poll(runtime);
    ++runtime->preview_generation;
    if (runtime->preview_generation == 0U) {
        ++runtime->preview_generation;
    }
    if (runtime->animation_player != NULL &&
        !runtime->preview_destroy_requested) {
        bsp_wallpaper_animation_request_stop(runtime->animation_player);
    }
    if (!runtime->preview_stop_posted &&
        runtime->preview_item_id != 0U) {
        runtime->preview_stop_item_id = runtime->preview_item_id;
        (void)preview_post_pending_stop(runtime);
    }
    runtime->preview_active = false;
    runtime->preview_item_id = 0U;
    runtime->preview_request_sequence = 0U;
    runtime->preview_media_kind = 0U;
    memset(runtime->preview_blob_key, 0,
           sizeof(runtime->preview_blob_key));
    runtime->frame_present = NULL;
    runtime->frame_present_context = NULL;
    (void)preview_destroy_if_stopped(runtime);
    if (preview_retirement_complete(runtime)) {
        cancel_preview_retirement(runtime);
    } else if (runtime->preview_retire_timer == NULL) {
        runtime->preview_retire_timer = lv_timer_create(
            preview_retire_timer_cb,
            WALLPAPER_RUNTIME_PREVIEW_RETIRE_DELAY_MS, runtime);
        if (runtime->preview_retire_timer == NULL) {
            preview_handoff_destroy(runtime);
        }
    }
    notify_cache_observer(runtime);
}

static void preview_poll_timer_cb(lv_timer_t *timer)
{
    wallpaper_runtime_t *runtime = lv_timer_get_user_data(timer);
    if (runtime == NULL || timer != runtime->preview_timer ||
        !runtime->preview_active ||
        runtime->animation_player == NULL || runtime->obscured) {
        return;
    }
    bsp_wallpaper_animation_frame_t frame = {0};
    if (!bsp_wallpaper_animation_poll_frame(
            runtime->animation_player,
            runtime->ports.now_us(runtime->ports.context), &frame)) {
        if (bsp_wallpaper_animation_take_stopped(
                runtime->animation_player, NULL)) {
            runtime->preview_failure = true;
            wallpaper_runtime_preview_stop(runtime);
        }
        return;
    }
    if (!wallpaper_runtime_borrow_frame(
            runtime, frame.slot, frame.sequence)) {
        wallpaper_runtime_drop_frame(
            runtime, frame.slot, frame.sequence);
        return;
    }
    if (frame.generation != runtime->preview_generation ||
        frame.descriptor == NULL || runtime->frame_present == NULL ||
        !runtime->frame_present(
            frame.descriptor, frame.slot, frame.sequence,
            runtime->frame_present_context)) {
        (void)wallpaper_runtime_retire_frame(
            runtime, frame.slot, frame.sequence);
    }
}

static bool preview_permission_matches(
    const wallpaper_runtime_t *runtime)
{
    return runtime->preview_active &&
           runtime->preview_item_id != 0U &&
           runtime->preview_request_sequence != 0U &&
           runtime->state.playback_item_id == runtime->preview_item_id &&
           runtime->state.playback_request_sequence ==
               runtime->preview_request_sequence;
}

static void preview_reconcile_state(wallpaper_runtime_t *runtime)
{
    const app_ui_wallpaper_item_t *item = preview_item(
        runtime, runtime->preview_item_id);
    if (runtime->preview_active &&
        (runtime->state.carousel.selected_item_id !=
             runtime->preview_item_id ||
         item == NULL ||
         item->media_kind != runtime->preview_media_kind ||
         strncmp(item->blob_key, runtime->preview_blob_key,
                 sizeof(runtime->preview_blob_key)) != 0)) {
        wallpaper_runtime_preview_stop(runtime);
        return;
    }
    if (!preview_permission_matches(runtime)) {
        return;
    }
    if (runtime->state.playback_permission ==
            APP_UI_WALLPAPER_PLAYBACK_DENIED ||
        runtime->state.error_code ==
            APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE) {
        runtime->preview_failure = true;
        wallpaper_runtime_preview_stop(runtime);
        return;
    }
    if (runtime->animation_player != NULL ||
        runtime->state.playback_permission !=
            APP_UI_WALLPAPER_PLAYBACK_ALLOWED) {
        return;
    }
    if (item == NULL ||
        item->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION ||
        bsp_wallpaper_animation_start(
            item->blob_key, runtime->preview_generation,
            &runtime->animation_player) != ESP_OK ||
        runtime->animation_player == NULL) {
        runtime->preview_failure = true;
        wallpaper_runtime_preview_stop(runtime);
        return;
    }
    runtime->preview_timer = lv_timer_create(
        preview_poll_timer_cb,
        WALLPAPER_RUNTIME_PREVIEW_FRAME_DELAY_MS, runtime);
    if (runtime->preview_timer == NULL) {
        runtime->preview_failure = true;
        bsp_wallpaper_animation_request_stop(runtime->animation_player);
        wallpaper_runtime_preview_stop(runtime);
    }
}

bool wallpaper_runtime_preview_request(
    wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_frame_present_t present, void *context)
{
    if (runtime == NULL || !runtime->initialized || item_id == 0U ||
        present == NULL || runtime->preview_active ||
        runtime->animation_player != NULL) {
        return false;
    }
    if (!preview_post_pending_stop(runtime)) {
        return false;
    }
    const wallpaper_cache_entry_t *entry =
        find_entry_const(runtime, item_id);
    if (entry == NULL || entry->state != WALLPAPER_CACHE_READY ||
        entry->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        return false;
    }
    ++runtime->preview_generation;
    if (runtime->preview_generation == 0U) {
        ++runtime->preview_generation;
    }
    runtime->preview_active = true;
    runtime->preview_failure = false;
    runtime->preview_stop_posted = false;
    runtime->preview_item_id = item_id;
    runtime->preview_media_kind = entry->media_kind;
    (void)snprintf(
        runtime->preview_blob_key,
        sizeof(runtime->preview_blob_key), "%s", entry->blob_key);
    runtime->frame_present = present;
    runtime->frame_present_context = context;
    if (!post_playback_command(
            runtime, APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST, item_id)) {
        wallpaper_runtime_preview_stop(runtime);
        return false;
    }
    notify_cache_observer(runtime);
    return true;
}

void wallpaper_runtime_preview_frame_draw_complete(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime == NULL || !runtime->initialized ||
        !wallpaper_runtime_retire_frame(runtime, slot, sequence)) {
        return;
    }
    (void)preview_destroy_if_stopped(runtime);
    if (preview_retirement_complete(runtime)) {
        cancel_preview_retirement(runtime);
    }
}

bool wallpaper_runtime_preview_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_preview_snapshot_t *snapshot)
{
    if (runtime == NULL || !runtime->initialized || snapshot == NULL) {
        return false;
    }
    *snapshot = (wallpaper_runtime_preview_snapshot_t){
        .item_id = runtime->preview_item_id,
        .outstanding_frames = runtime->preview_frame_token_count,
        .active = runtime->preview_active,
        .failure = runtime->preview_failure,
        .player_active = runtime->animation_player != NULL,
        .poll_timer_active = runtime->preview_timer != NULL,
        .retire_timer_active = runtime->preview_retire_timer != NULL,
    };
    return true;
}

bool wallpaper_runtime_init(
    wallpaper_runtime_t *runtime,
    const wallpaper_runtime_ports_t *ports)
{
    if (runtime == NULL || runtime->initialized) {
        return false;
    }
    memset(runtime, 0, sizeof(*runtime));
    runtime->ports = ports != NULL
        ? *ports : (wallpaper_runtime_ports_t){
            .paced_materialization = true,
            .context = runtime,
        };
    if (runtime->ports.materialize == NULL) {
        runtime->ports.materialize = default_materialize;
    }
    if (runtime->ports.release_image == NULL) {
        runtime->ports.release_image = default_release;
    }
    if (runtime->ports.resolve_builtin == NULL) {
        runtime->ports.resolve_builtin = default_builtin;
    }
    if (runtime->ports.post_command == NULL) {
        runtime->ports.post_command = default_post;
    }
    if (runtime->ports.now_ms == NULL) {
        runtime->ports.now_ms = default_now_ms;
    }
    if (runtime->ports.now_us == NULL) {
        runtime->ports.now_us = default_now_us;
    }
    if (ports == NULL) {
        runtime->ports.release_frame = default_release_frame;
    }
    runtime->image_cache.generation = 1U;
    runtime->initialized = true;
    return true;
}

void wallpaper_runtime_deinit(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    runtime->cache_observer = NULL;
    runtime->cache_observer_context = NULL;
    wallpaper_runtime_set_obscured(runtime, true);
    wallpaper_runtime_preview_stop(runtime);
    if (runtime->presentation != WALLPAPER_PRESENTATION_NONE) {
        wallpaper_runtime_detach(runtime, runtime->presentation);
    }
    while (runtime->preview_frame_token_count != 0U) {
        const wallpaper_runtime_frame_token_t token =
            runtime->preview_frame_tokens[
                runtime->preview_frame_token_count - 1U];
        wallpaper_runtime_preview_frame_draw_complete(
            runtime, token.slot, token.sequence);
    }
    cancel_preview_poll(runtime);
    cancel_preview_retirement(runtime);
    if (runtime->animation_player != NULL &&
        !runtime->preview_destroy_requested) {
        bsp_wallpaper_animation_request_stop(
            runtime->animation_player);
        bsp_wallpaper_animation_destroy(
            runtime->animation_player);
        runtime->animation_player = NULL;
    }
    runtime->preview_destroy_requested = false;
    if (runtime->cache_warm_timer != NULL) {
        lv_timer_del(runtime->cache_warm_timer);
        runtime->cache_warm_timer = NULL;
        runtime->image_cache.warm_scheduled = false;
    }
    clear_fallback(runtime);
    release_all(runtime);
    memset(runtime, 0, sizeof(*runtime));
}

wallpaper_runtime_t *wallpaper_runtime_shared(void)
{
    return &s_shared_runtime;
}

bool wallpaper_runtime_attach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation,
    wallpaper_surface_t *surface)
{
    if (runtime == NULL || !runtime->initialized ||
        presentation <= WALLPAPER_PRESENTATION_NONE ||
        presentation > WALLPAPER_PRESENTATION_MANAGEMENT ||
        (presentation == WALLPAPER_PRESENTATION_BROWSE &&
         surface == NULL) ||
        (surface != NULL &&
         (surface->root == NULL || surface->frame_borrowed))) {
        return false;
    }
    if (runtime->presentation != WALLPAPER_PRESENTATION_NONE) {
        if (runtime->presentation != presentation ||
            presentation != WALLPAPER_PRESENTATION_MANAGEMENT) {
            return false;
        }
        if (surface == NULL) {
            return true;
        }
        if (runtime->surface != NULL) {
            return false;
        }
    } else {
        runtime->presentation = presentation;
        if (runtime->state_reconcile_pending) {
            apply_state_now(runtime, &runtime->accepted_state);
        }
        if (presentation == WALLPAPER_PRESENTATION_BROWSE ||
            surface == NULL) {
            retry_failed(runtime);
        }
        update_fallback(runtime);
    }
    if (surface == NULL) {
        return true;
    }
    runtime->surface = surface;
    runtime->replaced_surface_callbacks = surface->callbacks;
    surface->callbacks = (wallpaper_surface_callbacks_t){
        .frame_retired = surface_frame_retired,
        .slide_complete = surface_slide_complete,
        .context = runtime,
    };
    wallpaper_surface_set_obscured(surface, runtime->obscured);
    refresh_surface(runtime);
    return true;
}

void wallpaper_runtime_detach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation)
{
    if (runtime == NULL || !runtime->initialized ||
        runtime->presentation != presentation) {
        return;
    }
    if (presentation == WALLPAPER_PRESENTATION_MANAGEMENT) {
        if (runtime->state_reconcile_pending) {
            apply_state_now(runtime, &runtime->accepted_state);
        }
        if (runtime->fallback_retry_timer != NULL) {
            lv_timer_del(runtime->fallback_retry_timer);
            runtime->fallback_retry_timer = NULL;
        }
        runtime->management_visual_committed = false;
        if (runtime->pending_item_id != 0U &&
            runtime->state.carousel.selected_item_id ==
                runtime->pending_item_id) {
            clear_pending(runtime);
        }
    }
    if (runtime->surface != NULL &&
        runtime->surface->frame_borrowed &&
        runtime->surface->frame_image != NULL) {
        (void)lv_obj_send_event(
            runtime->surface->frame_image,
            LV_EVENT_DRAW_POST, NULL);
    }
    if (runtime->surface != NULL) {
        wallpaper_surface_set_obscured(runtime->surface, true);
        settle_cancelled_slide(runtime);
        runtime->surface->callbacks =
            runtime->replaced_surface_callbacks;
    }
    runtime->replaced_surface_callbacks =
        (wallpaper_surface_callbacks_t){0};
    runtime->surface = NULL;
    runtime->presentation = WALLPAPER_PRESENTATION_NONE;
}

static void apply_state_now(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message)
{
    runtime->state = message->payload.wallpaper;
    runtime->state_reconcile_pending = false;
    reconcile(runtime);
    preview_reconcile_state(runtime);
    refresh_surface(runtime);
}

static void accept_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message,
    bool defer_reconcile)
{
    if (runtime == NULL || !runtime->initialized || message == NULL ||
        message->type != APP_UI_STATE_WALLPAPER) {
        return;
    }
    expire_pending(runtime);
    if (runtime->state_seen &&
        sequence_before(message->sequence, runtime->state_sequence)) {
        return;
    }
    runtime->state_sequence = message->sequence;
    runtime->state_seen = true;
    runtime->accepted_state = *message;
    if (runtime->fallback_retry_timer != NULL) {
        lv_timer_del(runtime->fallback_retry_timer);
        runtime->fallback_retry_timer = NULL;
    }
    const app_ui_wallpaper_state_t *next = &message->payload.wallpaper;
    const bool matching_transition =
        runtime->pending_item_id != 0U &&
        next->carousel.selected_item_id != runtime->pending_item_id &&
        next->carousel.transition_active != 0U &&
        next->carousel.transition_direction == runtime->pending_direction &&
        next->carousel.transition_target_item_id ==
            runtime->pending_item_id;
    const bool preserve_management_final =
        defer_reconcile &&
        runtime->presentation == WALLPAPER_PRESENTATION_MANAGEMENT &&
        runtime->pending_item_id != 0U &&
        next->carousel.selected_item_id == runtime->pending_item_id;
    if (!preserve_management_final) {
        accept_pending_state(runtime, next);
    }
    if (runtime->slide_active || runtime->slide_visual_committed) {
        if (matching_transition) {
            runtime->state_reconcile_pending = true;
            if (runtime->cache_warm_timer != NULL) {
                lv_timer_del(runtime->cache_warm_timer);
                runtime->cache_warm_timer = NULL;
                runtime->image_cache.warm_scheduled = false;
            }
            return;
        }
        if (runtime->slide_active) {
            runtime->state_reconcile_pending = true;
            if (runtime->cache_warm_timer != NULL) {
                lv_timer_del(runtime->cache_warm_timer);
                runtime->cache_warm_timer = NULL;
                runtime->image_cache.warm_scheduled = false;
            }
            return;
        }
        runtime->slide_visual_committed = false;
    }
    if (defer_reconcile) {
        runtime->state_reconcile_pending = true;
        if (runtime->cache_warm_timer != NULL) {
            lv_timer_del(runtime->cache_warm_timer);
            runtime->cache_warm_timer = NULL;
            runtime->image_cache.warm_scheduled = false;
        }
        return;
    }
    apply_state_now(runtime, message);
}

void wallpaper_runtime_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message)
{
    accept_state(runtime, message, false);
}

void wallpaper_runtime_state_deferred(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message)
{
    accept_state(runtime, message, true);
}

bool wallpaper_runtime_move(
    wallpaper_runtime_t *runtime, int8_t direction)
{
    if (runtime == NULL || !runtime->initialized ||
        runtime->presentation == WALLPAPER_PRESENTATION_NONE ||
        runtime->surface == NULL || (direction != -1 && direction != 1)) {
        return false;
    }
    expire_pending(runtime);
    if (runtime->transaction_phase != WALLPAPER_TRANSACTION_IDLE ||
        runtime->state.carousel.transition_active != 0U ||
        runtime->state.carousel.total_count <= 1U ||
        runtime->obscured ||
        !wallpaper_surface_can_slide(runtime->surface)) {
        return false;
    }
    const app_ui_wallpaper_slot_t *target = direction > 0
        ? &runtime->state.carousel.next
        : &runtime->state.carousel.previous;
    const wallpaper_cache_entry_t *current = find_ready(
        runtime, runtime->state.carousel.selected_item_id);
    const wallpaper_cache_entry_t *entry = target->valid != 0U
        ? find_ready(runtime, target->item.item_id) : NULL;
    if (current == NULL || current->descriptor == NULL ||
        entry == NULL || entry->descriptor == NULL) {
        return false;
    }
    ++runtime->command_sequence;
    if (runtime->command_sequence == 0U) {
        ++runtime->command_sequence;
    }
    if (!runtime->ports.post_command(
            direction > 0 ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
                          : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
            0U, runtime->command_sequence,
            runtime->ports.context)) {
        return false;
    }
    runtime->pending_item_id = entry->item_id;
    runtime->pending_direction = direction;
    runtime->transaction_phase = WALLPAPER_TRANSACTION_MOVE_PENDING;
    runtime->pending_started_ms =
        runtime->ports.now_ms(runtime->ports.context);
    refresh_surface(runtime);
    /* can_slide() is a same-task preflight; slide() cannot
       reject without violating the surface contract. Business admission is
       already committed, so no failure is reported beyond this point. */
    runtime->slide_active = wallpaper_surface_slide(
        runtime->surface, direction);
    runtime->slide_visual_committed = runtime->slide_active;
    return true;
}

bool wallpaper_runtime_management_move(
    wallpaper_runtime_t *runtime, int8_t direction,
    wallpaper_runtime_neighbor_t *neighbor)
{
    if (neighbor != NULL) {
        *neighbor = (wallpaper_runtime_neighbor_t){0};
    }
    if (runtime == NULL || !runtime->initialized || neighbor == NULL ||
        runtime->presentation != WALLPAPER_PRESENTATION_MANAGEMENT ||
        (direction != -1 && direction != 1)) {
        return false;
    }
    expire_pending(runtime);
    if (runtime->transaction_phase != WALLPAPER_TRANSACTION_IDLE ||
        runtime->state.carousel.transition_active != 0U ||
        runtime->obscured ||
        runtime->image_cache.warming ||
        runtime->state.carousel.total_count <= 1U ||
        runtime->fallback_item_id != 0U) {
        return false;
    }
    const uint16_t focused =
        runtime->fallback_item_id != 0U &&
                runtime->fallback_source_item_id ==
                    runtime->state.carousel.selected_item_id
            ? runtime->fallback_visible_index
            : runtime->state.carousel.selected_visible_index;
    const uint16_t total = runtime->state.carousel.total_count;
    const uint16_t target_index = direction > 0
        ? (uint16_t)((focused + 1U) % total)
        : (uint16_t)((focused + total - 1U) % total);
    const app_ui_wallpaper_slot_t *target = slot_for_visible_index(
        &runtime->state, target_index);
    const wallpaper_cache_entry_t *entry = target != NULL
        ? find_ready(runtime, target->item.item_id) : NULL;
    if (entry == NULL || entry->descriptor == NULL) {
        return false;
    }
    ++runtime->command_sequence;
    if (runtime->command_sequence == 0U) {
        ++runtime->command_sequence;
    }
    if (!runtime->ports.post_command(
            direction > 0 ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
                          : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE,
            0U, runtime->command_sequence,
            runtime->ports.context)) {
        return false;
    }
    runtime->pending_item_id = entry->item_id;
    runtime->pending_direction = direction;
    runtime->transaction_phase = WALLPAPER_TRANSACTION_MOVE_PENDING;
    runtime->pending_started_ms =
        runtime->ports.now_ms(runtime->ports.context);
    *neighbor = (wallpaper_runtime_neighbor_t){
        .descriptor = entry->descriptor,
        .item_id = entry->item_id,
        .direction = direction,
    };
    return true;
}

bool wallpaper_runtime_management_transition(
    wallpaper_runtime_t *runtime, uint32_t item_id, bool committed)
{
    if (runtime == NULL || !runtime->initialized || item_id == 0U ||
        runtime->presentation != WALLPAPER_PRESENTATION_MANAGEMENT) {
        return false;
    }
    expire_pending(runtime);
    if (committed) {
        if (runtime->pending_item_id != item_id) {
            return false;
        }
        runtime->management_visual_committed = true;
        return true;
    }
    runtime->cancel_item_id = item_id;
    runtime->cancel_started_sequence = runtime->state_sequence;
    runtime->transaction_phase =
        WALLPAPER_TRANSACTION_CANCEL_PENDING;
    if (!post_select(runtime, item_id)) {
        return false;
    }
    runtime->transaction_phase =
        WALLPAPER_TRANSACTION_CANCEL_POSTED;
    return true;
}

bool wallpaper_runtime_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_snapshot_t *snapshot)
{
    if (runtime == NULL || !runtime->initialized || snapshot == NULL) {
        return false;
    }
    const uint32_t ids[WALLPAPER_RUNTIME_CACHE_SLOTS] = {
        runtime->state.carousel.previous.item.item_id,
        runtime->state.carousel.current.item.item_id,
        runtime->state.carousel.next.item.item_id,
    };
    const wallpaper_cache_entry_t *previous =
        find_ready(runtime, ids[0]);
    const wallpaper_cache_entry_t *current =
        find_ready(runtime, ids[1]);
    const wallpaper_cache_entry_t *next =
        find_ready(runtime, ids[2]);
    app_ui_wallpaper_state_t presentation_state =
        runtime->state_reconcile_pending
            ? runtime->accepted_state.payload.wallpaper
            : runtime->state;
    const app_ui_wallpaper_slot_t *committed_slot = NULL;
    if (runtime->management_visual_committed &&
        (presentation_state.carousel.selected_item_id !=
             runtime->pending_item_id ||
         presentation_state.carousel.current.item.item_id !=
             runtime->pending_item_id)) {
        for (uint8_t index = 0U;
             index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
            const app_ui_wallpaper_slot_t *slot = slot_at(
                &runtime->state, index);
            if (slot != NULL && slot->valid != 0U &&
                slot->item.item_id == runtime->pending_item_id) {
                committed_slot = slot;
                break;
            }
        }
    }
    if (committed_slot != NULL &&
        committed_slot->item.item_id == runtime->pending_item_id) {
        const app_ui_wallpaper_slot_t old_previous =
            presentation_state.carousel.previous;
        const app_ui_wallpaper_slot_t old_current =
            presentation_state.carousel.current;
        const app_ui_wallpaper_slot_t old_next =
            presentation_state.carousel.next;
        if (runtime->pending_direction > 0) {
            presentation_state.carousel.previous = old_current;
            presentation_state.carousel.current = old_next;
            presentation_state.carousel.next =
                presentation_state.carousel.total_count == 2U
                    ? old_current : old_previous;
        } else {
            presentation_state.carousel.next = old_current;
            presentation_state.carousel.current = old_previous;
            presentation_state.carousel.previous =
                presentation_state.carousel.total_count == 2U
                    ? old_current : old_next;
        }
        presentation_state.carousel.selected_item_id =
            runtime->pending_item_id;
        presentation_state.carousel.selected_visible_index =
            presentation_state.carousel.current.visible_index;
        presentation_state.carousel.transition_direction = 0;
        presentation_state.carousel.transition_active = 0U;
        presentation_state.carousel.transition_target_item_id =
            runtime->pending_item_id;
        presentation_state.carousel.transition_target_visible_index =
            presentation_state.carousel.selected_visible_index;
    }
    const bool display_is_committed =
        presentation_state.carousel.selected_item_id !=
            runtime->state.carousel.selected_item_id;
    const bool display_is_fallback = !display_is_committed &&
        runtime->fallback_item_id != 0U &&
        runtime->fallback_source_item_id ==
            runtime->state.carousel.selected_item_id;
    const wallpaper_cache_entry_t *display = display_is_committed
        ? find_ready(runtime,
              presentation_state.carousel.selected_item_id)
        : (display_is_fallback
            ? find_ready(runtime, runtime->fallback_item_id)
            : current);
    bool any_visible = false;
    bool all_visible_failed = true;
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_item_t *item = desired_at(
            &runtime->state, index);
        if (item == NULL) {
            break;
        }
        any_visible = true;
        const wallpaper_cache_entry_t *entry = find_entry_const(
            runtime, item->item_id);
        if (entry == NULL || entry->state != WALLPAPER_CACHE_FAILED) {
            all_visible_failed = false;
        }
    }
    *snapshot = (wallpaper_runtime_snapshot_t){
        .previous_descriptor = previous != NULL
            ? previous->descriptor : NULL,
        .current_descriptor = current != NULL
            ? current->descriptor : NULL,
        .next_descriptor = next != NULL ? next->descriptor : NULL,
        .selected_item_id =
            presentation_state.carousel.selected_item_id,
        .state_sequence = runtime->state_sequence,
        .cache_generation = runtime->image_cache.generation,
        .state = presentation_state,
        .display_descriptor = display != NULL
            ? display->descriptor : NULL,
        .display_item_id = display != NULL ? display->item_id : 0U,
        .display_visible_index = display_is_fallback
            ? runtime->fallback_visible_index
            : presentation_state.carousel.selected_visible_index,
        .state_seen = runtime->state_seen,
        .local_image_error = runtime->local_image_error,
        .cache_warming = runtime->image_cache.warming,
        .cache_any_failed = runtime->image_cache.any_failed,
        .all_visible_failed = any_visible && all_visible_failed,
        .display_is_fallback = display_is_fallback,
    };
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        wallpaper_runtime_cache_snapshot_t *cache =
            &snapshot->cache[index];
        cache->descriptor = entry->descriptor;
        cache->item_id = entry->item_id;
        cache->state = entry->state;
        (void)snprintf(cache->name, sizeof(cache->name), "%s",
                       entry->name);
        for (uint8_t slot_index = 0U;
             slot_index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++slot_index) {
            const app_ui_wallpaper_slot_t *slot = slot_at(
                &runtime->state, slot_index);
            if (slot != NULL && slot->valid != 0U &&
                slot->item.item_id == entry->item_id) {
                cache->visible_index = slot->visible_index;
                break;
            }
        }
    }
    return true;
}

void wallpaper_runtime_set_obscured(
    wallpaper_runtime_t *runtime, bool obscured)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    runtime->obscured = obscured;
    if (runtime->surface != NULL) {
        wallpaper_surface_set_obscured(runtime->surface, obscured);
        if (obscured && runtime->slide_active) {
            settle_cancelled_slide(runtime);
        }
    }
}

bool wallpaper_runtime_borrow_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime == NULL || !runtime->initialized || sequence == 0U ||
        runtime->preview_frame_token_count >=
            WALLPAPER_RUNTIME_CACHE_SLOTS) {
        return false;
    }
    for (uint8_t index = 0U;
         index < runtime->preview_frame_token_count; ++index) {
        const wallpaper_runtime_frame_token_t *token =
            &runtime->preview_frame_tokens[index];
        if (token->slot == slot && token->sequence == sequence) {
            return false;
        }
    }
    runtime->preview_frame_tokens[
        runtime->preview_frame_token_count++] =
        (wallpaper_runtime_frame_token_t){
            .slot = slot, .sequence = sequence};
    return true;
}

bool wallpaper_runtime_retire_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime == NULL || !runtime->initialized || sequence == 0U) {
        return false;
    }
    for (uint8_t index = 0U;
         index < runtime->preview_frame_token_count; ++index) {
        const wallpaper_runtime_frame_token_t token =
            runtime->preview_frame_tokens[index];
        if (token.slot != slot || token.sequence != sequence) {
            continue;
        }
        --runtime->preview_frame_token_count;
        runtime->preview_frame_tokens[index] =
            runtime->preview_frame_tokens[
                runtime->preview_frame_token_count];
        release_frame_now(runtime, slot, sequence);
        if (runtime->preview_frame_token_count == 0U &&
            runtime->preview_destroy_requested) {
            runtime->animation_player = NULL;
            runtime->preview_destroy_requested = false;
        }
        return true;
    }
    return false;
}

void wallpaper_runtime_drop_frame(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime == NULL || !runtime->initialized || sequence == 0U) {
        return;
    }
    release_frame_now(runtime, slot, sequence);
}

static void retry_failed(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    bool retrying = false;
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        wallpaper_cache_entry_t *entry =
            &runtime->image_cache.entries[index];
        if (entry->custom && entry->state == WALLPAPER_CACHE_FAILED) {
            entry->descriptor = NULL;
            entry->state = WALLPAPER_CACHE_EMPTY;
            retrying = true;
        }
    }
    if (!retrying) {
        return;
    }
    runtime->image_cache.warm_cursor = 0U;
    update_cache_status(runtime);
    if (runtime->ports.paced_materialization) {
        if (!runtime->image_cache.warm_scheduled &&
            !schedule_warm(runtime)) {
            fail_unscheduled_warm(runtime);
        }
    } else {
        for (uint8_t index = 0U;
             index < runtime->image_cache.desired_count; ++index) {
            const app_ui_wallpaper_item_t *item =
                desired_at(&runtime->state, index);
            wallpaper_cache_entry_t *entry = item != NULL
                ? find_entry(runtime, item->item_id) : NULL;
            if (entry != NULL && entry->state == WALLPAPER_CACHE_EMPTY) {
                materialize_entry(runtime, entry, item);
            }
        }
        update_cache_status(runtime);
    }
}

void wallpaper_runtime_set_cache_observer(
    wallpaper_runtime_t *runtime,
    wallpaper_runtime_cache_observer_t observer,
    void *context)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    runtime->cache_observer = observer;
    runtime->cache_observer_context = context;
}
