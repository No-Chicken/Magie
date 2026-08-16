#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_io_worker_projection.h"

typedef struct {
    app_ui_wallpaper_slot_t slots[3];
} projection_fixture_t;

static bool fixture_slot_at(
    void *context, uint16_t index, app_ui_wallpaper_slot_t *slot)
{
    projection_fixture_t *fixture = context;
    if (fixture == NULL || slot == NULL || index >= 3U) {
        return false;
    }
    *slot = fixture->slots[index];
    return true;
}

int main(void)
{
    projection_fixture_t fixture = {0};
    const uint32_t ids[3] = {31U, 32U, 33U};
    for (uint16_t index = 0U; index < 3U; ++index) {
        fixture.slots[index].valid = 1U;
        fixture.slots[index].visible_index = index;
        fixture.slots[index].item.item_id = ids[index];
    }
    const wallpaper_projection_catalog_view_t view = {
        .catalog_revision = 19U,
        .total_count = 3U,
        .custom_capacity = 8U,
        .context = &fixture,
        .slot_at = fixture_slot_at,
    };
    const task_wallpaper_worker_command_t command = {
        .catalog_epoch = 7U,
        .type = TASK_WALLPAPER_WORKER_LOAD_CAROUSEL,
        .item_id = 33U,
        .request_sequence = 41U,
        .projection_generation = 12U,
        .navigation_request_sequence = 9U,
        .selected_visible_index = 1U,
    };
    const task_wallpaper_worker_command_t immutable = command;
    task_wallpaper_worker_result_t result;
    memset(&result, 0xa5, sizeof(result));
    assert(wallpaper_io_worker_projection_build_result(
        &view, &command, &result));
    assert(memcmp(&command, &immutable, sizeof(command)) == 0);
    assert(result.catalog_epoch == command.catalog_epoch);
    assert(result.radio_epoch == 0U);
    assert(result.type == TASK_WALLPAPER_RESULT_CATALOG);
    assert(result.payload.normalized_projection.worker_request_sequence ==
           command.request_sequence);
    assert(result.payload.normalized_projection.projection_generation ==
           command.projection_generation);
    assert(result.payload.normalized_projection.selected_item_id == 33U);
    assert(result.payload.normalized_projection.selected_visible_index == 2U);
    assert(result.payload.normalized_projection.normalization_reason ==
           TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM);
    assert(result.payload.normalized_projection.previous.item.item_id == 32U);
    assert(result.payload.normalized_projection.current.item.item_id == 33U);
    assert(result.payload.normalized_projection.next.item.item_id == 31U);

    puts("EEBADGE_WALLPAPER_IO_WORKER_PROJECTION_OK owner=task-result-admission");
    return 0;
}
