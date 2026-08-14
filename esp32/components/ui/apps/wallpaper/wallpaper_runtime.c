#include "wallpaper_runtime.h"

#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_animation.h"
#include "wallpaper_asset_registry.h"

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#endif

static wallpaper_runtime_t s_shared_runtime;

static void surface_frame_retired(
    uint8_t slot, uint32_t sequence, void *context)
{
    wallpaper_runtime_t *runtime = context;
    if (runtime != NULL && runtime->initialized &&
        runtime->ports.release_frame != NULL) {
        runtime->ports.release_frame(
            slot, sequence, runtime->ports.context);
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

static const wallpaper_cache_entry_t *find_ready(
    const wallpaper_runtime_t *runtime, uint32_t item_id)
{
    wallpaper_cache_entry_t *entry = find_entry(
        (wallpaper_runtime_t *)runtime, item_id);
    return entry != NULL && entry->state == WALLPAPER_CACHE_READY
        ? entry : NULL;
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
    runtime->pending_direction = 0;
    runtime->pending_deadline_ms = 0U;
    runtime->pending_select_posted = false;
}

static void expire_pending(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || runtime->pending_item_id == 0U ||
        runtime->ports.now_ms(runtime->ports.context) <
            runtime->pending_deadline_ms) {
        return;
    }
    clear_pending(runtime);
    refresh_surface(runtime);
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
            materialize_entry(runtime, entry, item);
        }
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

bool wallpaper_runtime_init(
    wallpaper_runtime_t *runtime,
    const wallpaper_runtime_ports_t *ports)
{
    if (runtime == NULL || runtime->initialized) {
        return false;
    }
    memset(runtime, 0, sizeof(*runtime));
    runtime->ports = ports != NULL
        ? *ports : (wallpaper_runtime_ports_t){0};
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
    runtime->image_cache.generation = 1U;
    runtime->initialized = true;
    return true;
}

void wallpaper_runtime_deinit(wallpaper_runtime_t *runtime)
{
    if (runtime == NULL || !runtime->initialized) {
        return;
    }
    wallpaper_runtime_set_obscured(runtime, true);
    if (runtime->presentation != WALLPAPER_PRESENTATION_NONE) {
        wallpaper_runtime_detach(runtime, runtime->presentation);
    }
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
    if (runtime == NULL || !runtime->initialized || surface == NULL ||
        surface->root == NULL ||
        presentation == WALLPAPER_PRESENTATION_NONE ||
        runtime->presentation != WALLPAPER_PRESENTATION_NONE) {
        return false;
    }
    runtime->presentation = presentation;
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

void wallpaper_runtime_detach(
    wallpaper_runtime_t *runtime,
    wallpaper_presentation_t presentation)
{
    if (runtime == NULL || !runtime->initialized ||
        runtime->presentation != presentation) {
        return;
    }
    if (runtime->surface != NULL &&
        runtime->surface->frame_borrowed &&
        runtime->surface->frame_image != NULL) {
        (void)lv_obj_send_event(
            runtime->surface->frame_image,
            LV_EVENT_DRAW_POST, NULL);
    }
    if (runtime->surface != NULL) {
        runtime->surface->callbacks =
            runtime->replaced_surface_callbacks;
    }
    runtime->replaced_surface_callbacks =
        (wallpaper_surface_callbacks_t){0};
    runtime->surface = NULL;
    runtime->presentation = WALLPAPER_PRESENTATION_NONE;
}

void wallpaper_runtime_state(
    wallpaper_runtime_t *runtime, const app_ui_msg_t *message)
{
    if (runtime == NULL || !runtime->initialized || message == NULL ||
        message->type != APP_UI_STATE_WALLPAPER ||
        (runtime->state_seen &&
         sequence_before(message->sequence, runtime->state_sequence))) {
        return;
    }
    runtime->state_sequence = message->sequence;
    runtime->state_seen = true;
    runtime->state = message->payload.wallpaper;
    if (runtime->pending_item_id != 0U &&
        runtime->state.carousel.selected_item_id ==
            runtime->pending_item_id) {
        clear_pending(runtime);
    } else if (runtime->pending_item_id != 0U &&
               !runtime->pending_select_posted &&
               runtime->state.carousel.transition_active != 0U &&
               runtime->state.carousel.transition_direction ==
                   runtime->pending_direction &&
               runtime->state.carousel.transition_target_item_id ==
                   runtime->pending_item_id) {
        ++runtime->command_sequence;
        if (runtime->command_sequence == 0U) {
            ++runtime->command_sequence;
        }
        runtime->pending_select_posted =
            runtime->ports.post_command(
                APP_UI_CMD_WALLPAPER_SELECT,
                runtime->pending_item_id,
                runtime->command_sequence,
                runtime->ports.context);
    }
    if (!runtime->management_warm_scheduler) {
        reconcile(runtime);
    }
    if (runtime->pending_item_id != 0U &&
        !is_desired(runtime->image_cache.desired_item_ids,
                    runtime->image_cache.desired_count,
                    runtime->pending_item_id)) {
        clear_pending(runtime);
    }
    refresh_surface(runtime);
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
    if (runtime->pending_item_id != 0U ||
        runtime->state.carousel.total_count <= 1U) {
        return false;
    }
    const app_ui_wallpaper_slot_t *target = direction > 0
        ? &runtime->state.carousel.next
        : &runtime->state.carousel.previous;
    const wallpaper_cache_entry_t *entry = target->valid != 0U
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
    runtime->pending_select_posted = false;
    runtime->pending_deadline_ms =
        runtime->ports.now_ms(runtime->ports.context) +
        WALLPAPER_RUNTIME_ACK_TIMEOUT_MS;
    refresh_surface(runtime);
    if (!wallpaper_surface_slide(runtime->surface, direction)) {
        clear_pending(runtime);
        refresh_surface(runtime);
        return false;
    }
    return true;
}

bool wallpaper_runtime_snapshot(
    const wallpaper_runtime_t *runtime,
    wallpaper_runtime_snapshot_t *snapshot)
{
    if (runtime == NULL || !runtime->initialized || snapshot == NULL) {
        return false;
    }
    expire_pending((wallpaper_runtime_t *)runtime);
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
    *snapshot = (wallpaper_runtime_snapshot_t){
        .previous_descriptor = previous != NULL
            ? previous->descriptor : NULL,
        .current_descriptor = current != NULL
            ? current->descriptor : NULL,
        .next_descriptor = next != NULL ? next->descriptor : NULL,
        .selected_item_id = runtime->state.carousel.selected_item_id,
        .state_sequence = runtime->state_sequence,
        .cache_generation = runtime->image_cache.generation,
        .state = runtime->state,
    };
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
