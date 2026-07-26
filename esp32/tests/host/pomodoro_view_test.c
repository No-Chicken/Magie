#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pomodoro_animation.h"
#include "pomodoro_view.h"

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
    uint32_t toggle_count;
    uint32_t reset_count;
    uint32_t settings_count;
    uint32_t hold_begin_count;
    uint32_t hold_release_count;
    uint32_t hold_cancel_count;
} callback_counts_t;

void pomodoro_animation_progress(lv_obj_t *arc, int32_t value)
{
    lv_arc_set_value(arc, value);
}

void pomodoro_animation_stop(lv_obj_t *arc)
{
    (void)arc;
}

static void on_toggle(void *context)
{
    ++((callback_counts_t *)context)->toggle_count;
}

static void on_reset(void *context)
{
    ++((callback_counts_t *)context)->reset_count;
}

static void on_settings(bool open, void *context)
{
    assert(open);
    ++((callback_counts_t *)context)->settings_count;
}

static void on_duration(uint8_t phase, uint32_t seconds, void *context)
{
    (void)phase;
    (void)seconds;
    (void)context;
    assert(!"Task 2 face must not apply a duration");
}

static void on_hold_begin(void *context)
{
    ++((callback_counts_t *)context)->hold_begin_count;
}

static void on_hold_release(void *context)
{
    ++((callback_counts_t *)context)->hold_release_count;
}

static void on_hold_cancel(void *context)
{
    ++((callback_counts_t *)context)->hold_cancel_count;
}

static pomodoro_view_callbacks_t callbacks(callback_counts_t *counts)
{
    return (pomodoro_view_callbacks_t){
        .toggle = on_toggle,
        .reset = on_reset,
        .settings = on_settings,
        .duration = on_duration,
        .hold_begin = on_hold_begin,
        .hold_release = on_hold_release,
        .hold_cancel = on_hold_cancel,
        .context = counts,
    };
}

static app_ui_pomodoro_state_t focus_state(void)
{
    return (app_ui_pomodoro_state_t){
        .remaining_seconds = 1500U,
        .duration_seconds = 1500U,
        .phase = 0U,
        .running = 0U,
        .focus_ordinal = 1U,
    };
}

static void assert_label_box(lv_obj_t *label, int32_t width,
                             int32_t line_height)
{
    assert(label != NULL);
    assert(fake_lvgl_width(label) == width);
    assert(fake_lvgl_height(label) == line_height);
    assert(fake_lvgl_label_long_mode(label) == LV_LABEL_LONG_DOT);
}

static void assert_face_geometry_and_copy(const pomodoro_view_t *view)
{
    assert(fake_lvgl_width(view->surface) == 464);
    assert(fake_lvgl_height(view->surface) == 464);
    assert(fake_lvgl_radius(view->surface) == LV_RADIUS_CIRCLE);
    assert(fake_lvgl_bg_color(view->surface) == 0x080D18U);
    assert((fake_lvgl_flags(view->surface) & LV_OBJ_FLAG_CLICKABLE) != 0U);

    assert(fake_lvgl_width(view->main_arc) == 258);
    assert(fake_lvgl_height(view->main_arc) == 258);
    assert(fake_lvgl_align(view->main_arc) == LV_ALIGN_TOP_MID);
    assert(fake_lvgl_align_x(view->main_arc) == 0);
    assert(fake_lvgl_align_y(view->main_arc) == 92);
    assert(fake_lvgl_arc_min(view->main_arc) == 0);
    assert(fake_lvgl_arc_max(view->main_arc) == 100);
    assert(fake_lvgl_arc_rotation(view->main_arc) == 270);
    assert(fake_lvgl_arc_width(view->main_arc, LV_PART_MAIN) == 16);
    assert(fake_lvgl_arc_width(view->main_arc, LV_PART_INDICATOR) == 16);
    assert(fake_lvgl_arc_color(view->main_arc, LV_PART_MAIN) == 0x24354FU);
    assert(fake_lvgl_arc_color(view->main_arc, LV_PART_INDICATOR) ==
           0xFF6B4AU);

    assert(strcmp(fake_lvgl_label_text(view->title), "Pomodoro") == 0);
    assert(strcmp(fake_lvgl_label_text(view->status), "Ready to focus") == 0);
    assert(strcmp(fake_lvgl_label_text(view->timer), "25:00") == 0);
    assert(strcmp(fake_lvgl_label_text(view->ordinal), "Session 1 / 4") == 0);
    assert(strcmp(fake_lvgl_label_text(view->task), "Focus task") == 0);
    assert(strcmp(fake_lvgl_label_text(view->primary_label), "Start") == 0);
    assert_label_box(view->title, 180, 28);
    assert(fake_lvgl_align_y(view->title) == 25);
    assert_label_box(view->status, 220, 16);
    assert(fake_lvgl_align_y(view->status) == 68);
    assert_label_box(view->timer, 240, 58);
    assert(fake_lvgl_align_y(view->timer) == 168);
    assert_label_box(view->ordinal, 200, 16);
    assert(fake_lvgl_align_y(view->ordinal) == 242);
    assert_label_box(view->task, 250, 20);
    assert(fake_lvgl_align_y(view->task) == 278);
    assert_label_box(view->primary_label, 120, 20);
    assert(fake_lvgl_align_y(view->primary_label) == 14);

    assert(fake_lvgl_bg_color(view->primary) == 0xFF6B4AU);
    assert(fake_lvgl_width(view->primary) == 158);
    assert(fake_lvgl_height(view->primary) == 52);
    assert(fake_lvgl_align_x(view->primary) == -34);
    assert(fake_lvgl_align_y(view->primary) == 354);
    assert(fake_lvgl_bg_color(view->reset) == 0x17243AU);
    assert(fake_lvgl_width(view->reset) == 52);
    assert(fake_lvgl_height(view->reset) == 52);
    assert(fake_lvgl_align_x(view->reset) == 93);
    assert(fake_lvgl_align_y(view->reset) == 354);
    assert(fake_lvgl_width(view->timer_hit) == 260);
    assert(fake_lvgl_height(view->timer_hit) == 74);
    assert(fake_lvgl_align_y(view->timer_hit) == 158);
    assert(fake_lvgl_text_color(view->status) == 0xFF6B4AU);
    assert(fake_lvgl_text_color(view->task) == 0xD8E5F7U);
    assert(fake_lvgl_text_color(view->ordinal) == 0xAAB8CCU);

    for (size_t index = 0U; index < 4U; ++index) {
        assert(view->dots[index] != NULL);
        assert(fake_lvgl_width(view->dots[index]) == 9);
        assert(fake_lvgl_height(view->dots[index]) == 9);
        assert(fake_lvgl_align_x(view->dots[index]) ==
               ((int32_t)index * 22) - 33);
        assert(fake_lvgl_align_y(view->dots[index]) == 428);
        assert(fake_lvgl_bg_color(view->dots[index]) == 0xFF6B4AU);
        assert(fake_lvgl_bg_opa(view->dots[index]) ==
               (index == 0U ? LV_OPA_COVER : LV_OPA_30));
    }

    assert(fake_lvgl_width(view->hold_arc) == 420);
    assert(fake_lvgl_height(view->hold_arc) == 420);
    assert(fake_lvgl_arc_rotation(view->hold_arc) == 270);
    assert(fake_lvgl_arc_width(view->hold_arc, LV_PART_INDICATOR) == 10);
    assert(fake_lvgl_arc_color(view->hold_arc, LV_PART_INDICATOR) ==
           0xFFFFFFU);
    assert((fake_lvgl_flags(view->hold_arc) & LV_OBJ_FLAG_HIDDEN) != 0U);
}

static void test_face_updates_in_place(void)
{
    fake_lvgl_reset();
    callback_counts_t counts = {0};
    pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
    pomodoro_view_t view = {0};
    lv_obj_t *parent = lv_obj_create(NULL);
    assert(parent != NULL);
    assert(pomodoro_view_create(&view, parent, &view_callbacks));

    app_ui_pomodoro_state_t state = focus_state();
    pomodoro_view_update(&view, &state);
    assert_face_geometry_and_copy(&view);

    const uint32_t initial_live_objects = fake_lvgl_live_object_count();
    const uint32_t initial_callbacks =
        fake_lvgl_registered_callback_count();
    assert(initial_callbacks == 19U);
    for (size_t index = 0U; index < 5U; ++index) {
        static const lv_event_code_t hold_events[] = {
            LV_EVENT_PRESSED,
            LV_EVENT_RELEASED,
            LV_EVENT_PRESS_LOST,
            LV_EVENT_INDEV_RESET,
            LV_EVENT_CANCEL,
        };
        assert(fake_lvgl_event_count(
                   view.surface, hold_events[index]) == 1U);
        assert(fake_lvgl_event_count(
                   view.primary, hold_events[index]) == 1U);
        assert(fake_lvgl_event_count(
                   view.reset, hold_events[index]) == 1U);
    }
    assert(fake_lvgl_event_count(view.primary, LV_EVENT_CLICKED) == 1U);
    assert(fake_lvgl_event_count(view.reset, LV_EVENT_CLICKED) == 1U);
    assert(fake_lvgl_event_count(view.timer_hit, LV_EVENT_CLICKED) == 1U);
    for (uint32_t second = 0U; second < 120U; ++second) {
        state.remaining_seconds = state.duration_seconds - second;
        state.running = 1U;
        pomodoro_view_update(&view, &state);
        pomodoro_view_set_hold_progress(&view, true,
                                        (uint8_t)(second % 101U));
    }

    assert(fake_lvgl_live_object_count() == initial_live_objects);
    assert(fake_lvgl_registered_callback_count() == initial_callbacks);
    assert(fake_lvgl_clean_call_count() == 0U);
    assert(strcmp(fake_lvgl_label_text(view.status), "Focusing") == 0);
    assert(strcmp(fake_lvgl_label_text(view.timer), "23:01") == 0);
    assert(strcmp(fake_lvgl_label_text(view.primary_label), "Pause") == 0);
    assert(fake_lvgl_arc_value(view.main_arc) == 93);

    state.phase = 1U;
    state.running = 0U;
    state.duration_seconds = 300U;
    state.remaining_seconds = 300U;
    state.focus_ordinal = 3U;
    pomodoro_view_update(&view, &state);
    assert(strcmp(fake_lvgl_label_text(view.status), "Short break") == 0);
    assert(strcmp(fake_lvgl_label_text(view.ordinal), "Session 3 / 4") == 0);
    assert(fake_lvgl_text_color(view.status) == 0x66E3FFU);
    assert(fake_lvgl_arc_color(view.main_arc, LV_PART_INDICATOR) ==
           0x66E3FFU);
    assert(fake_lvgl_bg_color(view.primary) == 0x66E3FFU);
    for (size_t index = 0U; index < 4U; ++index) {
        assert(fake_lvgl_bg_color(view.dots[index]) == 0x66E3FFU);
        assert(fake_lvgl_bg_opa(view.dots[index]) ==
               (index < 3U ? LV_OPA_COVER : LV_OPA_30));
    }

    state.phase = 2U;
    pomodoro_view_update(&view, &state);
    assert(strcmp(fake_lvgl_label_text(view.status), "Long break") == 0);

    pomodoro_view_set_hold_progress(&view, true, 255U);
    assert(fake_lvgl_arc_value(view.hold_arc) == 100);
    assert((fake_lvgl_flags(view.hold_arc) & LV_OBJ_FLAG_HIDDEN) == 0U);
    pomodoro_view_set_hold_progress(&view, false, 47U);
    assert(fake_lvgl_arc_value(view.hold_arc) == 47);
    assert((fake_lvgl_flags(view.hold_arc) & LV_OBJ_FLAG_HIDDEN) != 0U);

    assert(lv_obj_send_event(view.surface, LV_EVENT_PRESSED, NULL) ==
           LV_RESULT_OK);
    assert(lv_obj_send_event(view.surface, LV_EVENT_RELEASED, NULL) ==
           LV_RESULT_OK);
    assert(lv_obj_send_event(view.surface, LV_EVENT_CANCEL, NULL) ==
           LV_RESULT_OK);
    assert(counts.hold_begin_count == 1U);
    assert(counts.hold_release_count == 1U);
    assert(counts.hold_cancel_count == 1U);
    assert(lv_obj_send_event(view.primary, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(lv_obj_send_event(view.reset, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(lv_obj_send_event(view.timer_hit, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(counts.toggle_count == 1U);
    assert(counts.reset_count == 1U);
    assert(counts.settings_count == 1U);

    pomodoro_view_destroy(&view);
    assert(view.surface == NULL);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);
    lv_obj_delete(parent);
    fake_lvgl_reset();
}

static void test_partial_create_failure_is_retryable(void)
{
    fake_lvgl_reset();
    callback_counts_t counts = {0};
    pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
    pomodoro_view_t view = {0};
    lv_obj_t *parent = lv_obj_create(NULL);
    assert(parent != NULL);

    fake_lvgl_fail_create_after(7U);
    assert(!pomodoro_view_create(&view, parent, &view_callbacks));
    assert(view.surface == NULL);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    assert(pomodoro_view_create(&view, parent, &view_callbacks));
    pomodoro_view_destroy(&view);
    assert(fake_lvgl_live_object_count() == 1U);
    lv_obj_delete(parent);
    fake_lvgl_reset();
}

int main(void)
{
    test_face_updates_in_place();
    test_partial_create_failure_is_retryable();
    puts("EEBADGE_POMODORO_VIEW_OK snapshots=120 persistent=1");
    return 0;
}
