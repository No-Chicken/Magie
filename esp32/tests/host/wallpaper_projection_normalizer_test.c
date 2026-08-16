#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_projection_normalizer.h"

typedef struct {
    app_ui_wallpaper_slot_t slots[5];
    uint16_t total;
} catalog_fixture_t;

static app_ui_wallpaper_slot_t fixture_slot(uint16_t index, uint32_t item_id)
{
    app_ui_wallpaper_slot_t slot = {0};
    slot.visible_index = index;
    slot.valid = 1U;
    slot.item.item_id = item_id;
    slot.item.kind = APP_UI_WALLPAPER_ITEM_BUILT_IN;
    slot.item.available = 1U;
    slot.item.media_kind = APP_UI_WALLPAPER_MEDIA_STATIC;
    slot.item.frame_count = 1U;
    return slot;
}

static bool fixture_slot_at(
    void *context, uint16_t index, app_ui_wallpaper_slot_t *slot)
{
    const catalog_fixture_t *fixture = context;
    if (fixture == NULL || slot == NULL || index >= fixture->total) {
        return false;
    }
    *slot = fixture->slots[index];
    return true;
}

static void assert_zero_slot(const app_ui_wallpaper_slot_t *slot)
{
    const app_ui_wallpaper_slot_t zero = {0};
    assert(memcmp(slot, &zero, sizeof(zero)) == 0);
}

static void assert_exact_slot(
    const app_ui_wallpaper_slot_t *actual,
    const app_ui_wallpaper_slot_t *expected)
{
    assert(memcmp(actual, expected, sizeof(*actual)) == 0);
}

static void assert_case(uint16_t total, uint8_t mode)
{
    catalog_fixture_t fixture = {.total = total};
    for (uint16_t index = 0U; index < total; ++index) {
        fixture.slots[index] = fixture_slot(
            index, UINT32_C(1000) + index);
    }
    task_wallpaper_worker_command_t command = {
        .catalog_epoch = 7U,
        .type = TASK_WALLPAPER_WORKER_LOAD_CAROUSEL,
        .item_id = UINT32_C(9000),
        .request_sequence = UINT32_C(41),
        .projection_generation = UINT32_C(19),
        .navigation_request_sequence = UINT32_C(23),
        .selected_visible_index = UINT16_MAX,
    };
    uint16_t expected_index = UINT16_MAX;
    uint8_t expected_reason = TASK_WALLPAPER_NORMALIZATION_EMPTY;
    if (total != 0U && mode == 0U) {
        expected_index = (uint16_t)(total / 2U);
        command.item_id = fixture.slots[expected_index].item.item_id;
        command.selected_visible_index = 0U;
        expected_reason = TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM;
    } else if (total != 0U && mode == 1U) {
        expected_index = total > 1U ? 1U : 0U;
        command.selected_visible_index = expected_index;
        expected_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX;
    } else if (total != 0U) {
        expected_index = (uint16_t)(total - 1U);
        command.selected_visible_index = UINT16_MAX;
        expected_reason =
            TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX;
    }
    const wallpaper_projection_catalog_view_t view = {
        .catalog_revision = UINT32_C(77),
        .total_count = total,
        .custom_capacity = 8U,
        .context = &fixture,
        .slot_at = fixture_slot_at,
    };
    task_wallpaper_normalized_projection_result_t result;
    memset(&result, 0xa5, sizeof(result));
    assert(wallpaper_projection_normalize(&view, &command, &result));
    assert(result.worker_request_sequence == command.request_sequence);
    assert(result.projection_generation == command.projection_generation);
    assert(result.validated_catalog_revision == view.catalog_revision);
    assert(result.requested_item_id == command.item_id);
    assert(result.requested_former_visible_index ==
           command.selected_visible_index);
    assert(result.total_count == total);
    assert(result.custom_capacity == 8U);
    assert(result.normalization_reason == expected_reason);
    assert(result.reserved == 0U);

    if (total == 0U) {
        assert(result.selected_item_id == 0U);
        assert(result.replacement_item_id == 0U);
        assert(result.selected_visible_index == UINT16_MAX);
        assert(result.replacement_visible_index == UINT16_MAX);
        assert_zero_slot(&result.previous);
        assert_zero_slot(&result.current);
        assert_zero_slot(&result.next);
        return;
    }

    const uint16_t previous = (uint16_t)(
        (expected_index + total - 1U) % total);
    const uint16_t next = (uint16_t)((expected_index + 1U) % total);
    assert(result.selected_item_id ==
           fixture.slots[expected_index].item.item_id);
    assert(result.selected_visible_index == expected_index);
    assert_exact_slot(&result.previous, &fixture.slots[previous]);
    assert_exact_slot(&result.current, &fixture.slots[expected_index]);
    assert_exact_slot(&result.next, &fixture.slots[next]);
    if (expected_reason == TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        assert(result.replacement_item_id == 0U);
        assert(result.replacement_visible_index == UINT16_MAX);
    } else {
        assert(result.replacement_item_id == result.selected_item_id);
        assert(result.replacement_visible_index == expected_index);
    }
}

static void test_normalizer_requested_former_last_empty_and_modulo(void)
{
    const uint16_t totals[] = {0U, 2U, 3U, 5U};
    for (size_t total_index = 0U;
         total_index < sizeof(totals) / sizeof(totals[0]);
         ++total_index) {
        for (uint8_t mode = 0U; mode < 3U; ++mode) {
            assert_case(totals[total_index], mode);
        }
    }

    task_wallpaper_normalized_projection_result_t result = {0};
    task_wallpaper_worker_command_t command = {0};
    wallpaper_projection_catalog_view_t view = {0};
    assert(!wallpaper_projection_normalize(NULL, &command, &result));
    assert(!wallpaper_projection_normalize(&view, &command, &result));
    view.slot_at = fixture_slot_at;
    assert(!wallpaper_projection_normalize(&view, NULL, &result));
    assert(!wallpaper_projection_normalize(&view, &command, NULL));
}

int main(void)
{
    test_normalizer_requested_former_last_empty_and_modulo();
    puts("EEBADGE_WALLPAPER_PROJECTION_NORMALIZER_OK totals=0/2/3/5 modulo=exact");
    return 0;
}
