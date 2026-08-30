#include "wallpaper_runtime.h"

#include <stdio.h>
#include <string.h>

#include "eebadge/wallpaper_animation.h"
#include "lv_lib_pm.h"
#include "wallpaper_asset_registry.h"

#define WALLPAPER_RUNTIME_WARM_DELAY_MS 20U
#define WALLPAPER_RUNTIME_CORRUPT_RETRY_DELAY_MS 20U
#define WALLPAPER_RUNTIME_CORRUPT_POST_ATTEMPTS 3U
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
static void update_cache_status(wallpaper_runtime_t *runtime);
static void retry_failed(wallpaper_runtime_t *runtime);
static void refresh_surface(wallpaper_runtime_t *runtime);
static bool post_playback_command(
    wallpaper_runtime_t *runtime,
    app_ui_command_type_t type, uint32_t item_id);
static void pump_corrupt_command(wallpaper_runtime_t *runtime);
static bool schedule_corrupt_retry(wallpaper_runtime_t *runtime);

static void init_raw_frame_descriptor(
    lv_image_dsc_t *descriptor, const uint8_t *pixels)
{
    *descriptor = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .w = WALLPAPER_ANIMATION_WIDTH,
            .h = WALLPAPER_ANIMATION_HEIGHT,
            .stride = WALLPAPER_ANIMATION_STRIDE,
        },
        .data_size = WALLPAPER_ANIMATION_FRAME_BYTES,
        .data = pixels,
    };
}


static void release_frame_now(
    wallpaper_runtime_t *runtime, uint8_t slot, uint32_t sequence)
{
    if (runtime->ports.release_frame != NULL) {
        runtime->ports.release_frame(
            slot, sequence, runtime->ports.context);
    } else if (runtime->animation_player != NULL) {
        wallpaper_animation_player_release(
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


static bool sequence_before(uint32_t candidate, uint32_t baseline)
{
    return candidate != baseline &&
           (uint32_t)(candidate - baseline) >= 0x80000000U;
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

static const wallpaper_cache_entry_t *find_cache_entry_const(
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

static const lv_image_dsc_t *builtin_fallback(
    const wallpaper_runtime_t *runtime, uint32_t *item_id,
    uint16_t *visible_index)
{
    if (item_id != NULL) {
        *item_id = 0U;
    }
    if (visible_index != NULL) {
        *visible_index = 0U;
    }
    for (uint8_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_slot_t *slot = slot_at(&runtime->state, index);
        if (slot == NULL || slot->valid == 0U ||
            slot->item.kind != APP_UI_WALLPAPER_ITEM_BUILT_IN) {
            continue;
        }
        const wallpaper_cache_entry_t *entry = find_ready(
            runtime, slot->item.item_id);
        if (entry != NULL && entry->descriptor != NULL) {
            if (item_id != NULL) {
                *item_id = entry->item_id;
            }
            if (visible_index != NULL) {
                *visible_index = slot->visible_index;
            }
            return entry->descriptor;
        }
    }
    return runtime->ports.resolve_builtin(
        "builtin/eepaki", runtime->ports.context);
}

static bool failure_is_corrupt(wallpaper_animation_failure_t failure)
{
    return failure == WALLPAPER_ANIMATION_FAILURE_CRC ||
           failure == WALLPAPER_ANIMATION_FAILURE_FORMAT;
}

static void clear_corrupt_pending(
    wallpaper_runtime_t *runtime, wallpaper_cache_entry_t *entry)
{
    if (runtime == NULL || entry == NULL) {
        return;
    }
    if (runtime->corrupt_attempt_item_id == entry->item_id) {
        runtime->corrupt_attempt_item_id = 0U;
    }
    entry->corrupt_pending = false;
    entry->corrupt_attempted = false;
    entry->corrupt_last_attempt_state_sequence = 0U;
    entry->corrupt_retry_state_sequence = 0U;
    entry->corrupt_post_failures = 0U;
}

static void pump_corrupt_command(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized ||
        !runtime->state_seen) {
        return;
    }
    wallpaper_cache_entry_t *entry = find_entry(
        runtime, runtime->corrupt_attempt_item_id);
    if (entry == NULL || !entry->corrupt_pending) {
        runtime->corrupt_attempt_item_id = 0U;
        entry = NULL;
        for (uint8_t index = 0U;
             index < runtime->image_cache.desired_count; ++index) {
            const app_ui_wallpaper_item_t *item =
                desired_at(&runtime->state, index);
            wallpaper_cache_entry_t *candidate = item != NULL
                ? find_entry(runtime, item->item_id) : NULL;
            if (candidate != NULL && candidate->corrupt_pending) {
                entry = candidate;
                runtime->corrupt_attempt_item_id = candidate->item_id;
                break;
            }
        }
    }
    if (entry == NULL ||
        runtime->state.delete_state !=
            APP_UI_WALLPAPER_DELETE_CLOSED ||
        runtime->state.error_code ==
            APP_UI_WALLPAPER_ERROR_DELETE_FAILED ||
        runtime->corrupt_retry_timer != NULL ||
        (entry->corrupt_attempted &&
         entry->corrupt_last_attempt_state_sequence ==
             runtime->state_sequence)) {
        return;
    }
    if (entry->corrupt_retry_state_sequence !=
            runtime->state_sequence) {
        entry->corrupt_retry_state_sequence =
            runtime->state_sequence;
        entry->corrupt_post_failures = 0U;
    }
    if (entry->corrupt_post_failures >=
        WALLPAPER_RUNTIME_CORRUPT_POST_ATTEMPTS) {
        return;
    }
    if (post_playback_command(
            runtime, APP_UI_CMD_WALLPAPER_CORRUPT,
            entry->item_id)) {
        entry->corrupt_attempted = true;
        entry->corrupt_last_attempt_state_sequence =
            runtime->state_sequence;
        entry->corrupt_post_failures = 0U;
        return;
    }
    ++entry->corrupt_post_failures;
    if (entry->corrupt_post_failures <
        WALLPAPER_RUNTIME_CORRUPT_POST_ATTEMPTS) {
        (void)schedule_corrupt_retry(runtime);
    }
}

static void corrupt_retry_timer_cb(lv_timer_t *timer)
{
    wallpaper_runtime_t *runtime = lv_timer_get_user_data(timer);
    if (runtime == NULL || timer != runtime->corrupt_retry_timer) {
        lv_timer_del(timer);
        return;
    }
    runtime->corrupt_retry_timer = NULL;
    lv_timer_del(timer);
    pump_corrupt_command(runtime);
}

static bool schedule_corrupt_retry(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || runtime->corrupt_retry_timer != NULL) {
        return false;
    }
    runtime->corrupt_retry_timer = lv_timer_create(
        corrupt_retry_timer_cb,
        WALLPAPER_RUNTIME_CORRUPT_RETRY_DELAY_MS, runtime);
    if (runtime->corrupt_retry_timer == NULL) {
        return false;
    }
    lv_timer_set_repeat_count(runtime->corrupt_retry_timer, 1);
    return true;
}

static void handle_animation_failure(
    wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_animation_failure_t failure)
{
    wallpaper_cache_entry_t *entry = find_entry(runtime, item_id);
    if (entry != NULL && entry->custom &&
        entry->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        entry->state = WALLPAPER_CACHE_FAILED;
        if (failure_is_corrupt(failure)) {
            entry->corrupt_pending = true;
        }
    }
    update_cache_status(runtime);
    refresh_surface(runtime);
    if (entry != NULL && entry->animation_cover.pixels != NULL) {
        if (entry->descriptor != NULL) {
            wallpaper_surface_unbind_descriptor(
                runtime->surface, entry->descriptor);
        }
        runtime->ports.release_cover(
            &entry->animation_cover, runtime->ports.context);
        memset(&entry->animation_cover_descriptor, 0,
               sizeof(entry->animation_cover_descriptor));
        entry->descriptor = NULL;
    }
    pump_corrupt_command(runtime);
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
    if (runtime->corrupt_attempt_item_id == entry->item_id) {
        runtime->corrupt_attempt_item_id = 0U;
    }
    if (entry->custom) {
        if (entry->descriptor != NULL) {
            wallpaper_surface_unbind_descriptor(
                runtime->surface, entry->descriptor);
        }
        if (entry->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION &&
            entry->animation_cover.pixels != NULL) {
            runtime->ports.release_cover(
                &entry->animation_cover, runtime->ports.context);
        } else if (bsp_wallpaper_image_is_loaded(&entry->image)) {
            runtime->ports.release_image(
                &entry->image, runtime->ports.context);
        }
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
        if (entry->state == WALLPAPER_CACHE_READY) {
            clear_corrupt_pending(runtime, entry);
        }
        return;
    }
    if (item->media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        wallpaper_animation_failure_t failure =
            WALLPAPER_ANIMATION_FAILURE_NONE;
        const esp_err_t cover_result = runtime->ports.load_cover(
            item->blob_key, &entry->animation_cover, &failure,
            runtime->ports.context);
        if (cover_result == ESP_OK &&
            entry->animation_cover.pixels != NULL &&
            entry->animation_cover.bytes ==
                WALLPAPER_ANIMATION_FRAME_BYTES) {
            init_raw_frame_descriptor(
                &entry->animation_cover_descriptor,
                entry->animation_cover.pixels);
            entry->descriptor = &entry->animation_cover_descriptor;
            entry->state = WALLPAPER_CACHE_READY;
            clear_corrupt_pending(runtime, entry);
            return;
        }
        if (cover_result == ESP_OK) {
            failure = WALLPAPER_ANIMATION_FAILURE_FORMAT;
        } else if (failure == WALLPAPER_ANIMATION_FAILURE_NONE) {
            failure = WALLPAPER_ANIMATION_FAILURE_READ;
        }
        if (entry->animation_cover.pixels != NULL) {
            runtime->ports.release_cover(
                &entry->animation_cover, runtime->ports.context);
        }
        handle_animation_failure(runtime, item->item_id, failure);
    } else if (runtime->ports.materialize(
            item, &entry->image, runtime->ports.context) == ESP_OK &&
        bsp_wallpaper_image_is_loaded(&entry->image)) {
        entry->descriptor = &entry->image.descriptor;
        entry->state = WALLPAPER_CACHE_READY;
        clear_corrupt_pending(runtime, entry);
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
    const wallpaper_cache_entry_t *selected_entry =
        find_cache_entry_const(
            runtime, runtime->state.carousel.selected_item_id);
    const lv_image_dsc_t *current_descriptor = current != NULL
        ? current->descriptor : NULL;
    if (current_descriptor == NULL && selected_entry != NULL &&
        selected_entry->state == WALLPAPER_CACHE_FAILED &&
        selected_entry->media_kind ==
            APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        current_descriptor = builtin_fallback(runtime, NULL, NULL);
    }
    const app_ui_wallpaper_slot_t *next =
        &runtime->state.carousel.next;
    const uint32_t incoming_id = next->valid != 0U
        ? next->item.item_id : 0U;
    const wallpaper_cache_entry_t *incoming =
        find_ready(runtime, incoming_id);
    const wallpaper_surface_render_t render = {
        .current = current_descriptor,
        .incoming = incoming != NULL ? incoming->descriptor : NULL,
        .incoming_direction = incoming != NULL ? 1 : 0,
    };
    (void)wallpaper_surface_render(runtime->surface, &render);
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

static const app_ui_wallpaper_slot_t *projected_slot_at(
    const wallpaper_runtime_t *runtime, size_t index)
{
    if (runtime == NULL || index >= WALLPAPER_RUNTIME_CACHE_SLOTS) {
        return NULL;
    }
    const app_ui_wallpaper_slot_t *slot =
        slot_at(&runtime->state, (uint8_t)index);
    return slot != NULL && slot->valid != 0U ? slot : NULL;
}

static void clear_fallback(wallpaper_runtime_t *runtime)
{
    runtime->local_image_error = false;
}

static void update_fallback(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->state_seen) {
        return;
    }
    const wallpaper_cache_entry_t *current = find_cache_entry_const(
        runtime, runtime->state.carousel.current.item.item_id);
    runtime->local_image_error = current != NULL &&
        current->state == WALLPAPER_CACHE_FAILED;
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
        bool preserve_corrupt_pending = false;
        bool preserve_corrupt_attempted = false;
        uint32_t preserve_corrupt_state_sequence = 0U;
        uint32_t preserve_corrupt_retry_sequence = 0U;
        uint8_t preserve_corrupt_post_failures = 0U;
        if (identity_matches(entry, item)) {
            if (entry->state == WALLPAPER_CACHE_FAILED &&
                !runtime->ports.paced_materialization &&
                entry->attempt_sequence != runtime->state_sequence) {
                preserve_corrupt_pending = entry->corrupt_pending;
                preserve_corrupt_attempted = entry->corrupt_attempted;
                preserve_corrupt_state_sequence =
                    entry->corrupt_last_attempt_state_sequence;
                preserve_corrupt_retry_sequence =
                    entry->corrupt_retry_state_sequence;
                preserve_corrupt_post_failures =
                    entry->corrupt_post_failures;
                release_entry(runtime, entry);
            } else {
                continue;
            }
        } else if (entry != NULL) {
            release_entry(runtime, entry);
        }
        entry = empty_entry(runtime);
        if (entry != NULL && item != NULL) {
            entry->corrupt_pending = preserve_corrupt_pending;
            entry->corrupt_attempted = preserve_corrupt_attempted;
            entry->corrupt_last_attempt_state_sequence =
                preserve_corrupt_state_sequence;
            entry->corrupt_retry_state_sequence =
                preserve_corrupt_retry_sequence;
            entry->corrupt_post_failures =
                preserve_corrupt_post_failures;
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
    return bsp_wallpaper_image_load_rgb565(item->blob_key, image);
}

static void default_release(
    bsp_wallpaper_image_t *image, void *context)
{
    (void)context;
    bsp_wallpaper_image_release(image);
}

static esp_err_t default_load_cover(
    const char *blob_key, wallpaper_animation_cover_t *cover,
    wallpaper_animation_failure_t *failure,
    void *context)
{
    (void)context;
    return wallpaper_animation_cover_load(blob_key, cover, failure);
}

static void default_release_cover(
    wallpaper_animation_cover_t *cover, void *context)
{
    (void)context;
    wallpaper_animation_cover_release(cover);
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
        wallpaper_animation_player_release(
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
    pump_corrupt_command(runtime);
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
        !wallpaper_animation_player_take_stopped(
            runtime->animation_player, NULL)) {
        return false;
    }
    wallpaper_animation_player_destroy(runtime->animation_player);
    runtime->animation_player = NULL;
    return true;
}

static void preview_handoff_destroy(wallpaper_runtime_t *runtime)
{
    if (runtime->animation_player == NULL ||
        runtime->preview_destroy_requested) {
        return;
    }
    wallpaper_animation_player_request_stop(runtime->animation_player);
    wallpaper_animation_player_destroy(runtime->animation_player);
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
    if (runtime->surface != NULL) {
        wallpaper_surface_retire_frame(runtime->surface);
    }
    ++runtime->preview_generation;
    if (runtime->preview_generation == 0U) {
        ++runtime->preview_generation;
    }
    if (runtime->animation_player != NULL &&
        !runtime->preview_destroy_requested) {
        wallpaper_animation_player_request_stop(runtime->animation_player);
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
    wallpaper_animation_player_frame_t frame = {0};
    if (!wallpaper_animation_player_poll(
            runtime->animation_player,
            runtime->ports.now_us(runtime->ports.context), &frame)) {
        wallpaper_animation_player_diagnostics_t diagnostics = {0};
        if (wallpaper_animation_player_take_stopped(
                runtime->animation_player, &diagnostics)) {
            const wallpaper_animation_failure_t failure =
                diagnostics.crc_failures != 0U
                    ? WALLPAPER_ANIMATION_FAILURE_CRC
                    : (diagnostics.format_failures != 0U
                           ? WALLPAPER_ANIMATION_FAILURE_FORMAT
                           : WALLPAPER_ANIMATION_FAILURE_READ);
            handle_animation_failure(
                runtime, runtime->preview_item_id, failure);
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
    bool accepted = false;
    if (frame.generation == runtime->preview_generation &&
        frame.pixels != NULL && frame.slot < 3U &&
        runtime->frame_present != NULL) {
        init_raw_frame_descriptor(
            &runtime->preview_frame_descriptors[frame.slot], frame.pixels);
        accepted = runtime->frame_present(
            &runtime->preview_frame_descriptors[frame.slot],
            frame.slot, frame.sequence,
            runtime->frame_present_context);
    }
    if (!accepted) {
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
        handle_animation_failure(
            runtime, runtime->preview_item_id,
            WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        runtime->preview_failure = true;
        wallpaper_runtime_preview_stop(runtime);
        return;
    }
    if (runtime->animation_player != NULL ||
        runtime->state.playback_permission !=
            APP_UI_WALLPAPER_PLAYBACK_ALLOWED) {
        return;
    }
    wallpaper_animation_failure_t failure =
        WALLPAPER_ANIMATION_FAILURE_NONE;
    if (item == NULL ||
        item->media_kind != APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        failure = WALLPAPER_ANIMATION_FAILURE_ARGUMENT;
    } else if (wallpaper_animation_player_start(
                   item->blob_key, runtime->preview_generation,
                   &runtime->animation_player, &failure) != ESP_OK ||
               runtime->animation_player == NULL) {
        if (failure == WALLPAPER_ANIMATION_FAILURE_NONE) {
            failure = WALLPAPER_ANIMATION_FAILURE_RESOURCE;
        }
    } else {
        failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    }
    if (failure != WALLPAPER_ANIMATION_FAILURE_NONE) {
        handle_animation_failure(
            runtime, runtime->preview_item_id, failure);
        runtime->preview_failure = true;
        wallpaper_runtime_preview_stop(runtime);
        return;
    }
    runtime->preview_timer = lv_timer_create(
        preview_poll_timer_cb,
        WALLPAPER_RUNTIME_PREVIEW_FRAME_DELAY_MS, runtime);
    if (runtime->preview_timer == NULL) {
        handle_animation_failure(
            runtime, runtime->preview_item_id,
            WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        runtime->preview_failure = true;
        wallpaper_animation_player_request_stop(runtime->animation_player);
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
        find_cache_entry_const(runtime, item_id);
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
    if (runtime->ports.load_cover == NULL) {
        runtime->ports.load_cover = default_load_cover;
    }
    if (runtime->ports.release_cover == NULL) {
        runtime->ports.release_cover = default_release_cover;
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
    if (runtime->surface != NULL) {
        wallpaper_runtime_detach(runtime);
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
        wallpaper_animation_player_request_stop(
            runtime->animation_player);
        wallpaper_animation_player_destroy(
            runtime->animation_player);
        runtime->animation_player = NULL;
    }
    runtime->preview_destroy_requested = false;
    if (runtime->cache_warm_timer != NULL) {
        lv_timer_del(runtime->cache_warm_timer);
        runtime->cache_warm_timer = NULL;
        runtime->image_cache.warm_scheduled = false;
    }
    if (runtime->corrupt_retry_timer != NULL) {
        lv_timer_del(runtime->corrupt_retry_timer);
        runtime->corrupt_retry_timer = NULL;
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
    wallpaper_runtime_t *runtime, wallpaper_surface_t *surface)
{
    if (runtime == NULL || !runtime->initialized || surface == NULL ||
        surface->root == NULL || surface->frame_borrowed ||
        runtime->surface != NULL) {
        return false;
    }
    if (runtime->state_reconcile_pending) {
        apply_state_now(runtime, &runtime->accepted_state);
    }
    retry_failed(runtime);
    update_fallback(runtime);
    runtime->surface = surface;
    runtime->replaced_surface_callbacks = surface->callbacks;
    surface->callbacks = (wallpaper_surface_callbacks_t){
        .frame_retired = surface_frame_retired,
        .context = runtime,
    };
    wallpaper_surface_set_obscured(surface, runtime->obscured);
    refresh_surface(runtime);
    return true;
}

void wallpaper_runtime_detach(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized ||
        runtime->surface == NULL) {
        return;
    }
    if (runtime->state_reconcile_pending) {
        apply_state_now(runtime, &runtime->accepted_state);
    }
    wallpaper_surface_t *const surface = runtime->surface;
    if (surface->root != NULL && lv_obj_is_valid(surface->root)) {
        wallpaper_surface_clear_sources(surface);
        wallpaper_surface_retire_frame(surface);
        wallpaper_surface_set_obscured(surface, true);
        surface->callbacks = runtime->replaced_surface_callbacks;
    }
    runtime->replaced_surface_callbacks =
        (wallpaper_surface_callbacks_t){0};
    runtime->surface = NULL;
}



static void apply_state_now(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message)
{
    runtime->state = message->payload.wallpaper;
    runtime->state_reconcile_pending = false;
    reconcile(runtime);
    preview_reconcile_state(runtime);
    refresh_surface(runtime);
    pump_corrupt_command(runtime);
}

static void accept_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message,
    bool defer_reconcile)
{
    if (runtime == NULL || !runtime->initialized || message == NULL ||
        message->type != APP_UI_STATE_WALLPAPER) {
        return;
    }
    if (runtime->state_seen &&
        sequence_before(message->sequence, runtime->state_sequence)) {
        return;
    }
    runtime->state_sequence = message->sequence;
    runtime->state_seen = true;
    runtime->accepted_state = *message;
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

static wallpaper_runtime_neighbor_result_t resolve_slot(
    const wallpaper_runtime_t *runtime,
    const app_ui_wallpaper_slot_t *slot,
    int8_t direction, wallpaper_runtime_neighbor_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (runtime == NULL || out == NULL || slot == NULL ||
        slot->valid == 0U) {
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    out->item_id = slot->item.item_id;
    out->catalog_revision = runtime->state.carousel.catalog_revision;
    out->cache_generation = runtime->image_cache.generation;
    out->visible_index = slot->visible_index;
    out->direction = direction;
    const wallpaper_cache_entry_t *entry =
        find_cache_entry_const(runtime, out->item_id);
    if (entry == NULL || entry->state == WALLPAPER_CACHE_EMPTY ||
        entry->state == WALLPAPER_CACHE_STALE) {
        return WALLPAPER_RUNTIME_NEIGHBOR_LOADING;
    }
    if (entry->state == WALLPAPER_CACHE_FAILED) {
        return WALLPAPER_RUNTIME_NEIGHBOR_FAILED;
    }
    if (entry->state != WALLPAPER_CACHE_READY ||
        entry->descriptor == NULL) {
        return WALLPAPER_RUNTIME_NEIGHBOR_LOADING;
    }
    out->descriptor = entry->descriptor;
    return WALLPAPER_RUNTIME_NEIGHBOR_READY;
}

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_neighbor(
    const wallpaper_runtime_t *runtime, uint32_t anchor_item_id,
    uint16_t anchor_visible_index, int8_t direction,
    wallpaper_runtime_neighbor_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (runtime == NULL || out == NULL || !runtime->state_seen ||
        runtime->obscured || (direction != -1 && direction != 1) ||
        runtime->state.navigation.projection.status !=
            APP_UI_WALLPAPER_PROJECTION_READY ||
        runtime->state.carousel.total_count < 2U) {
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    const app_ui_wallpaper_slot_t *anchor = slot_for_visible_index(
        &runtime->state, anchor_visible_index);
    if (anchor == NULL || anchor->item.item_id != anchor_item_id) {
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    const uint16_t total = runtime->state.carousel.total_count;
    const uint16_t target_visible_index = direction > 0
        ? (uint16_t)((anchor_visible_index + 1U) % total)
        : (uint16_t)((anchor_visible_index + total - 1U) % total);
    return resolve_slot(
        runtime,
        slot_for_visible_index(&runtime->state, target_visible_index),
        direction,
        out);
}

wallpaper_runtime_neighbor_result_t wallpaper_runtime_resolve_item(
    const wallpaper_runtime_t *runtime, uint32_t item_id,
    wallpaper_runtime_neighbor_t *out)
{
    if (out == NULL) {
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    memset(out, 0, sizeof(*out));
    if (runtime == NULL || !runtime->state_seen || runtime->obscured ||
        item_id == 0U) {
        return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
    }
    for (size_t index = 0U;
         index < WALLPAPER_RUNTIME_CACHE_SLOTS; ++index) {
        const app_ui_wallpaper_slot_t *slot =
            projected_slot_at(runtime, index);
        if (slot != NULL && slot->item.item_id == item_id) {
            return resolve_slot(runtime, slot, 0, out);
        }
    }
    return WALLPAPER_RUNTIME_NEIGHBOR_UNAVAILABLE;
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
    const wallpaper_cache_entry_t *display = current;
    uint16_t display_visible_index =
        presentation_state.carousel.selected_visible_index;
    bool display_is_fallback = false;
    if (display == NULL && runtime->local_image_error) {
        const app_ui_wallpaper_slot_t *fallback_slots[2] = {
            &runtime->state.carousel.next,
            &runtime->state.carousel.previous,
        };
        for (size_t index = 0U; index < 2U; ++index) {
            const app_ui_wallpaper_slot_t *slot = fallback_slots[index];
            const wallpaper_cache_entry_t *candidate =
                slot->valid != 0U
                    ? find_ready(runtime, slot->item.item_id) : NULL;
            if (candidate != NULL &&
                candidate->media_kind !=
                    APP_UI_WALLPAPER_MEDIA_ANIMATION) {
                display = candidate;
                display_visible_index = slot->visible_index;
                display_is_fallback = true;
                break;
            }
        }
    }
    const lv_image_dsc_t *display_descriptor = display != NULL
        ? display->descriptor : NULL;
    uint32_t display_item_id = display != NULL ? display->item_id : 0U;
    const wallpaper_cache_entry_t *selected_entry =
        find_cache_entry_const(
            runtime, runtime->state.carousel.selected_item_id);
    if (display_descriptor == NULL && runtime->local_image_error &&
        selected_entry != NULL &&
        selected_entry->media_kind ==
            APP_UI_WALLPAPER_MEDIA_ANIMATION) {
        display_descriptor = builtin_fallback(
            runtime, &display_item_id, &display_visible_index);
        display_is_fallback = display_descriptor != NULL;
    }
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
        const wallpaper_cache_entry_t *entry = find_cache_entry_const(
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
        .display_descriptor = display_descriptor,
        .display_item_id = display_item_id,
        .display_visible_index = display_visible_index,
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
    pump_corrupt_command(runtime);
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
