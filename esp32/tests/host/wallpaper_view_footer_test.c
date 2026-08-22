#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "wallpaper_view.h"

#define EXPECTED_FOOTER_VISIBLE_MS 3000U
#define EXPECTED_FOOTER_FADE_MS 180U

const lv_font_t eepaki_font_12 = {.line_height = 12U};
const lv_font_t eepaki_font_16 = {.line_height = 16U};
const lv_font_t eepaki_font_18 = {.line_height = 18U};
const lv_font_t eepaki_font_20 = {.line_height = 20U};
const lv_font_t eepaki_font_22 = {.line_height = 22U};
const lv_font_t eepaki_font_28 = {.line_height = 28U};
const lv_font_t eepaki_font_36 = {.line_height = 36U};
const lv_font_t eepaki_font_38 = {.line_height = 38U};
const lv_font_t eepaki_font_58 = {.line_height = 58U};

typedef struct {
    lv_obj_t *screen;
    lv_obj_t *root;
    lv_obj_t *footer;
    lv_image_dsc_t current;
    lv_image_dsc_t neighbor;
    wallpaper_view_render_data_t data;
    wallpaper_view_callbacks_t callbacks;
    uint32_t gesture_id;
    uint32_t presentation_generation;
} footer_fixture_t;

static wallpaper_navigation_preview_result_t preview(
    uint32_t gesture_id, int8_t direction,
    wallpaper_navigation_preview_t *result, void *context)
{
    footer_fixture_t *fixture = context;
    fixture->gesture_id = gesture_id;
    *result = (wallpaper_navigation_preview_t){
        .result = WALLPAPER_NAV_PREVIEW_READY,
        .neighbor = {
            .descriptor = &fixture->neighbor,
            .item_id = 20U,
            .catalog_revision = 1U,
            .cache_generation = 1U,
            .visible_index = 1U,
            .direction = direction,
        },
        .session_epoch = 7U,
        .selection_generation = 1U,
    };
    return result->result;
}

static wallpaper_navigation_release_result_t release_navigation(
    uint32_t gesture_id, int8_t direction,
    const wallpaper_navigation_preview_t *preview_result,
    uint32_t presentation_generation, uint64_t release_ms,
    void *context)
{
    footer_fixture_t *fixture = context;
    (void)direction;
    (void)preview_result;
    (void)release_ms;
    assert(gesture_id == fixture->gesture_id);
    fixture->presentation_generation = presentation_generation;
    return WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
}

static void terminal(
    uint64_t session_epoch, uint32_t gesture_id,
    uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    footer_fixture_t *fixture = context;
    assert(session_epoch == 7U);
    assert(gesture_id == fixture->gesture_id);
    assert(presentation_generation == fixture->presentation_generation);
    assert(result == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    fixture->data.current_image = &fixture->neighbor;
    fixture->data.current_item_id = 20U;
    fixture->data.focused_index = 1U;
    (void)snprintf(
        fixture->data.title, sizeof(fixture->data.title), "Forest");
    assert(wallpaper_view_render_carousel(
        fixture->screen, &fixture->data, &fixture->callbacks));
}

static void pointer_event(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void fixture_open(footer_fixture_t *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    fake_lvgl_reset();
    fixture->screen = lv_obj_create(NULL);
    fixture->callbacks = (wallpaper_view_callbacks_t){
        .navigation_preview = preview,
        .navigation_release = release_navigation,
        .navigation_presentation_terminal = terminal,
        .context = fixture,
    };
    fixture->data = (wallpaper_view_render_data_t){
        .current_image = &fixture->current,
        .current_item_id = 10U,
        .focused_index = 0U,
        .total_count = 3U,
        .delete_state = APP_UI_WALLPAPER_DELETE_CLOSED,
        .input_enabled = true,
        .mode = WALLPAPER_VIEW_MODE_GALLERY,
    };
    (void)snprintf(
        fixture->data.title, sizeof(fixture->data.title), "Ocean");
    assert(wallpaper_view_render_carousel(
        fixture->screen, &fixture->data, &fixture->callbacks));
    fixture->root = wallpaper_view_surface()->root;
    fixture->footer = fake_lvgl_child_at(fixture->screen, 1U);
    assert(fixture->root != NULL && fixture->footer != NULL);
}

static void fixture_close(footer_fixture_t *fixture)
{
    wallpaper_view_stop();
    lv_obj_delete(fixture->screen);
}

static void horizontal_swipe(footer_fixture_t *fixture, int32_t distance)
{
    pointer_event(fixture->root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture->root, LV_EVENT_PRESSING, 188, 200);
    pointer_event(
        fixture->root, LV_EVENT_PRESSING, 200 - distance, 200);
    pointer_event(
        fixture->root, LV_EVENT_RELEASED, 200 - distance, 200);
}

static void test_footer_is_hidden_until_swipe_settles_then_fades(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);

    horizontal_swipe(&fixture, 100);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fake_lvgl_finish_animations();

    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(strcmp(fake_lvgl_label_text(fixture.footer), "Forest  2/3") == 0);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() ==
           EXPECTED_FOOTER_VISIBLE_MS);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    assert(fake_lvgl_all_animations_have_duration(
        EXPECTED_FOOTER_FADE_MS));

    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fixture_close(&fixture);
}

static void finish_rebound(footer_fixture_t *fixture)
{
    horizontal_swipe(fixture, 40);
    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture->footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
}

static void test_footer_rearms_and_rejects_stale_callbacks(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    finish_rebound(&fixture);

    fake_lvgl_capture_next_deleted_timer();
    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 188, 200);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count() == 1U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_capture_active_animation_callbacks() == 1U);
    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 188, 200);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_captured_animation_callbacks();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);

    wallpaper_view_cancel_input();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    pointer_event(fixture.root, LV_EVENT_PRESSED, 200, 200);
    pointer_event(fixture.root, LV_EVENT_PRESSING, 200, 212);
    pointer_event(fixture.root, LV_EVENT_RELEASED, 200, 212);
    fake_lvgl_finish_animations();
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    finish_rebound(&fixture);
    wallpaper_view_stop();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 0U);
    lv_obj_delete(fixture.screen);
}

static void test_ineligible_states_hide_only_the_footer(void)
{
    footer_fixture_t fixture;
    fixture_open(&fixture);
    finish_rebound(&fixture);
    lv_obj_t *status = fake_lvgl_child_at(fixture.screen, 2U);
    assert(status != NULL);

    fixture.data.status_visible = true;
    (void)snprintf(
        fixture.data.status, sizeof(fixture.data.status), "Uploading");
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) == 0U);

    fixture.data.empty = true;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    fixture.data.empty = false;
    fixture.data.mode = WALLPAPER_VIEW_MODE_PREVIEW;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);

    fixture.data.mode = WALLPAPER_VIEW_MODE_GALLERY;
    fixture.data.delete_state = APP_UI_WALLPAPER_DELETE_REVEALED;
    assert(wallpaper_view_render_carousel(
        fixture.screen, &fixture.data, &fixture.callbacks));
    assert((fake_lvgl_flags(fixture.footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
    fixture_close(&fixture);
}

int main(void)
{
    test_footer_is_hidden_until_swipe_settles_then_fades();
    test_footer_rearms_and_rejects_stale_callbacks();
    test_ineligible_states_hide_only_the_footer();
    puts("EEBADGE_WALLPAPER_VIEW_FOOTER_OK cases=3");
    return 0;
}
