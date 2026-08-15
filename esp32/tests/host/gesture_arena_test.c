#include <assert.h>
#include <stdio.h>

#include "gesture_router.h"

static gesture_router_input_t input_at(int32_t x, int32_t y)
{
    gesture_router_input_t input = {
        .display_width = 466,
        .display_height = 466,
        .top_edge_px = 48,
        .bottom_edge_px = 48,
    };
    input.origin.x = x;
    input.origin.y = y;
    input.point = input.origin;
    return input;
}

static void test_threshold_tie_and_one_time_axis_lock(void)
{
    gesture_router_t router;
    gesture_router_init(&router);
    gesture_router_input_t input = input_at(233, 233);

    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.x += 11;
    input.point.y += 11;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    input.point.x += 1;
    input.point.y += 1;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_WALLPAPER);

    /* Ties are horizontal, and an owner cannot be stolen after locking. */
    input.point.x = input.origin.x;
    input.point.y = input.origin.y + 90;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_WALLPAPER);
    assert(gesture_router_release(&router) == GESTURE_OWNER_WALLPAPER);
    assert(gesture_router_release(&router) == GESTURE_OWNER_NONE);
}

static void test_priority_edges_and_suppression(void)
{
    gesture_router_t router;
    gesture_router_init(&router);

    gesture_router_input_t input = input_at(233, 20);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y += 12;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    /* The global top-layer sensor owns top-edge discovery. A page-local
     * router must never independently claim the same press sequence. */
    input = input_at(233, 20);
    input.page_local = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y += 80;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_PAGE);
    gesture_router_cancel(&router);

    input = input_at(233, 233);
    input.sheet_control_hit = true;
    assert(gesture_router_press(&router, &input) ==
           GESTURE_OWNER_SETTINGS_SHEET);
    gesture_router_cancel(&router);

    /* Vertical motion away from an edge is not claimed by the shell. */
    input = input_at(233, 233);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y += 40;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    /* Wrong-way edge movement must not open either shell surface. */
    input = input_at(233, 20);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 40;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y += 40;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 12;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_LAUNCHER);
    gesture_router_cancel(&router);

    /* A bottom-origin horizontal drag still belongs to the wallpaper. */
    input = input_at(233, 445);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.x += 13;
    input.point.y -= 12;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_WALLPAPER);
    gesture_router_cancel(&router);

    input = input_at(233, 233);
    input.sheet_open = true;
    assert(gesture_router_press(&router, &input) ==
           GESTURE_OWNER_SETTINGS_SHEET);
    input.point.x += 80;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_SETTINGS_SHEET);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    input.drawer_open = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 60;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    input.transition_active = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 60;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    input.delete_lock = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 60;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);

    input = input_at(233, 445);
    input.preview_lock = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 60;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_NONE);
    gesture_router_cancel(&router);
}

static void test_modal_current_capture_and_cancel_cleanup(void)
{
    gesture_router_t router;
    gesture_router_init(&router);
    gesture_router_input_t input = input_at(233, 445);
    input.modal_capture = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_MODAL);
    input.point.y -= 100;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_MODAL);
    gesture_router_press_lost(&router);
    assert(gesture_router_owner(&router) == GESTURE_OWNER_NONE);

    input = input_at(233, 233);
    input.current_capture = GESTURE_OWNER_PAGE;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_PAGE);
    gesture_router_indev_reset(&router);
    assert(gesture_router_owner(&router) == GESTURE_OWNER_NONE);

    input = input_at(233, 233);
    input.page_local = true;
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y += 12;
    assert(gesture_router_update(&router, &input) == GESTURE_OWNER_PAGE);
    gesture_router_cancel(&router);
    assert(gesture_router_owner(&router) == GESTURE_OWNER_NONE);

    /* Cleanup admits a fresh independent press sequence. */
    input = input_at(233, 445);
    assert(gesture_router_press(&router, &input) == GESTURE_OWNER_NONE);
    input.point.y -= 12;
    assert(gesture_router_update(&router, &input) ==
           GESTURE_OWNER_LAUNCHER);
    assert(gesture_router_release(&router) == GESTURE_OWNER_LAUNCHER);
    assert(gesture_router_release(&router) == GESTURE_OWNER_NONE);
}

int main(void)
{
    test_threshold_tie_and_one_time_axis_lock();
    test_priority_edges_and_suppression();
    test_modal_current_capture_and_cancel_cleanup();
    puts("EEBADGE_GESTURE_ARENA_OK threshold=12 owner=single edges=global-top+local-bottom cleanup=4");
    return 0;
}
