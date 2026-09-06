#include "wallpaper_projection_normalizer.h"

#include <string.h>

bool wallpaper_projection_normalize(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_normalized_projection_result_t *result)
{
    if (catalog == NULL || command == NULL || result == NULL ||
        catalog->slot_at == NULL) {
        return false;
    }
    memset(result, 0, sizeof(*result));
    result->worker_request_sequence = command->request_sequence;
    result->projection_generation = command->projection_generation;
    result->validated_catalog_revision = catalog->catalog_revision;
    result->requested_item_id = command->item_id;
    result->requested_former_visible_index =
        command->selected_visible_index;
    result->custom_capacity = catalog->custom_capacity;
    result->total_count = catalog->total_count;
    result->selected_visible_index = UINT16_MAX;
    result->replacement_visible_index = UINT16_MAX;
    if (catalog->total_count == 0U) {
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_EMPTY;
        return true;
    }

    uint16_t selected = UINT16_MAX;
    for (uint16_t index = 0U; index < catalog->total_count; ++index) {
        app_ui_wallpaper_slot_t slot = {0};
        if (!catalog->slot_at(catalog->context, index, &slot)) {
            return false;
        }
        if (slot.valid && slot.visible_index == index &&
            slot.item.item_id == command->item_id) {
            selected = index;
            break;
        }
    }
    if (selected != UINT16_MAX) {
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM;
    } else if (command->selected_visible_index < catalog->total_count) {
        selected = command->selected_visible_index;
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX;
    } else {
        selected = (uint16_t)(catalog->total_count - 1U);
        result->normalization_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX;
    }
    const uint16_t previous = (uint16_t)(
        (selected + catalog->total_count - 1U) % catalog->total_count);
    const uint16_t next =
        (uint16_t)((selected + 1U) % catalog->total_count);
    if (!catalog->slot_at(
            catalog->context, previous, &result->previous) ||
        !catalog->slot_at(
            catalog->context, selected, &result->current) ||
        !catalog->slot_at(catalog->context, next, &result->next) ||
        !result->previous.valid ||
        result->previous.visible_index != previous ||
        !result->current.valid ||
        result->current.visible_index != selected ||
        !result->next.valid || result->next.visible_index != next ||
        result->previous.item.item_id == 0U ||
        result->current.item.item_id == 0U ||
        result->next.item.item_id == 0U) {
        memset(result, 0, sizeof(*result));
        return false;
    }
    result->selected_visible_index = selected;
    result->selected_item_id = result->current.item.item_id;
    if (result->normalization_reason !=
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        result->replacement_item_id = result->selected_item_id;
        result->replacement_visible_index = selected;
    }
    return true;
}
