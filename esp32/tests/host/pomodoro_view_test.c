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
    uint32_t settings_close_count;
    uint32_t duration_count;
    uint32_t hold_begin_count;
    uint32_t hold_release_count;
    uint32_t hold_cancel_count;
    uint8_t duration_phase;
    uint32_t duration_seconds;
} callback_counts_t;

typedef struct {
    bool alive;
    uint32_t calls;
    uint32_t stale_calls;
} async_probe_t;

static uint32_t s_delete_sequence;
static uint32_t s_parent_delete_order;
static uint32_t s_child_delete_order;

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
    callback_counts_t *counts = context;
    if (open) {
        ++counts->settings_count;
    } else {
        ++counts->settings_close_count;
    }
}

static void on_duration(uint8_t phase, uint32_t seconds, void *context)
{
    callback_counts_t *counts = context;
    ++counts->duration_count;
    counts->duration_phase = phase;
    counts->duration_seconds = seconds;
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

static void async_probe_cb(void *context)
{
    async_probe_t *probe = context;
    ++probe->calls;
    if (!probe->alive) {
        ++probe->stale_calls;
    }
}

static void parent_delete_cb(lv_event_t *event)
{
    (void)event;
    s_parent_delete_order = ++s_delete_sequence;
}

static void child_delete_cb(lv_event_t *event)
{
    (void)event;
    s_child_delete_order = ++s_delete_sequence;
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
    assert(fake_lvgl_arc_bg_start(view->main_arc) == 0);
    assert(fake_lvgl_arc_bg_end(view->main_arc) == 360);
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
    assert(fake_lvgl_shadow_width(view->primary) == 0);
    assert(fake_lvgl_shadow_width_was_set(view->primary));
    assert(fake_lvgl_bg_color(view->reset) == 0x17243AU);
    assert(fake_lvgl_width(view->reset) == 52);
    assert(fake_lvgl_height(view->reset) == 52);
    assert(fake_lvgl_align_x(view->reset) == 93);
    assert(fake_lvgl_align_y(view->reset) == 354);
    assert(fake_lvgl_shadow_width(view->reset) == 0);
    assert(fake_lvgl_shadow_width_was_set(view->reset));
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
    assert(initial_callbacks == 29U);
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

static void test_settings_overlay_is_persistent_and_hidden(void)
{
    fake_lvgl_reset();
    callback_counts_t counts = {0};
    pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
    pomodoro_view_t view = {0};
    lv_obj_t *parent = lv_obj_create(NULL);
    assert(parent != NULL);
    assert(pomodoro_view_create(&view, parent, &view_callbacks));

    assert(view.settings_overlay != NULL);
    assert(view.settings_panel != NULL);
    for (size_t index = 0U; index < 4U; ++index) {
        assert(view.rollers[index] != NULL);
    }
    assert(view.settings_hint != NULL);
    assert(view.cancel != NULL);
    assert(view.confirm != NULL);
    assert((fake_lvgl_flags(view.settings_overlay) &
            LV_OBJ_FLAG_HIDDEN) != 0U);
    lv_obj_t *settings_title =
        fake_lvgl_child_at(view.settings_panel, 0U);
    lv_obj_t *settings_colon =
        fake_lvgl_child_at(view.settings_panel, 1U);
    lv_obj_t *settings_hint =
        fake_lvgl_child_at(view.settings_panel, 2U);
    assert(strcmp(
               fake_lvgl_label_text(settings_title),
               "Set duration") == 0);
    assert(fake_lvgl_width(settings_title) == 180);
    assert(fake_lvgl_align_y(settings_title) == 18);
    assert(strcmp(fake_lvgl_label_text(settings_colon), ":") == 0);
    assert(fake_lvgl_align_y(settings_colon) == 99);
    assert(strcmp(
               fake_lvgl_label_text(settings_hint),
               "Swipe digits to adjust") == 0);
    assert(fake_lvgl_align_y(settings_hint) == 204);

    pomodoro_view_destroy(&view);
    lv_obj_delete(parent);
    fake_lvgl_reset();
}

static void set_digits(pomodoro_view_t *view, uint32_t m1, uint32_t m2,
                       uint32_t s1, uint32_t s2)
{
    const uint32_t digits[4] = {m1, m2, s1, s2};
    for (size_t index = 0U; index < 4U; ++index) {
        lv_roller_set_selected(
            view->rollers[index], digits[index], LV_ANIM_OFF);
    }
}

static void assert_digits(const pomodoro_view_t *view, uint32_t m1,
                          uint32_t m2, uint32_t s1, uint32_t s2)
{
    const uint32_t digits[4] = {m1, m2, s1, s2};
    for (size_t index = 0U; index < 4U; ++index) {
        assert(fake_lvgl_roller_selected(view->rollers[index]) ==
               digits[index]);
    }
}

static void assert_modal_input_never_begins_hold(
    pomodoro_view_t *view, callback_counts_t *counts)
{
    lv_obj_t *targets[] = {
        view->settings_overlay,
        view->settings_panel,
        view->cancel,
        view->confirm,
    };
    const uint32_t before = counts->hold_begin_count;
    for (size_t index = 0U;
         index < sizeof(targets) / sizeof(targets[0]); ++index) {
        assert(lv_obj_send_event(
                   targets[index], LV_EVENT_PRESSED, NULL) ==
               LV_RESULT_OK);
        assert(lv_obj_send_event(
                   targets[index], LV_EVENT_PRESS_LOST, NULL) ==
               LV_RESULT_OK);
        assert(lv_obj_send_event(
                   targets[index], LV_EVENT_CANCEL, NULL) ==
               LV_RESULT_OK);
    }
    for (size_t index = 0U; index < 4U; ++index) {
        assert(lv_obj_send_event(
                   view->rollers[index], LV_EVENT_PRESSED, NULL) ==
               LV_RESULT_OK);
        assert(fake_lvgl_roller_press_lost(
                   view->rollers[index],
                   fake_lvgl_roller_selected(view->rollers[index])) ==
               LV_RESULT_OK);
    }
    assert(counts->hold_begin_count == before);
}

static void test_settings_digits_validation_and_lifecycle(void)
{
    static const char ten_digits[] =
        "0\n1\n2\n3\n4\n5\n6\n7\n8\n9";
    static const char six_digits[] = "0\n1\n2\n3\n4\n5";
    fake_lvgl_reset();
    callback_counts_t counts = {0};
    pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
    pomodoro_view_t view = {0};
    lv_obj_t *parent = lv_obj_create(NULL);
    assert(parent != NULL);
    assert(pomodoro_view_create(&view, parent, &view_callbacks));

    app_ui_pomodoro_state_t state = focus_state();
    pomodoro_view_update(&view, &state);
    const uint32_t live_objects = fake_lvgl_live_object_count();
    const uint32_t registered_callbacks =
        fake_lvgl_registered_callback_count();

    for (size_t index = 0U; index < 4U; ++index) {
        assert(strcmp(
                   fake_lvgl_roller_options(view.rollers[index]),
                   index == 2U ? six_digits : ten_digits) == 0);
        assert(fake_lvgl_roller_option_count(view.rollers[index]) ==
               (index == 2U ? 6U : 10U));
        assert(fake_lvgl_roller_mode(view.rollers[index]) ==
               LV_ROLLER_MODE_INFINITE);
        assert(fake_lvgl_roller_visible_rows(view.rollers[index]) == 3U);
        assert((fake_lvgl_flags(view.rollers[index]) &
                LV_OBJ_FLAG_SCROLL_MOMENTUM) != 0U);
        assert((fake_lvgl_flags(view.rollers[index]) &
                LV_OBJ_FLAG_SCROLL_ELASTIC) != 0U);
        assert(fake_lvgl_scroll_snap_y(view.rollers[index]) ==
               LV_SCROLL_SNAP_CENTER);
        assert(fake_lvgl_event_count(
                   view.rollers[index], LV_EVENT_RELEASED) == 1U);
        assert(fake_lvgl_event_count(
                   view.rollers[index], LV_EVENT_PRESS_LOST) == 1U);
        assert(fake_lvgl_event_count(
                   view.rollers[index], LV_EVENT_VALUE_CHANGED) == 0U);
    }
    lv_roller_set_selected(view.rollers[0], 99U, LV_ANIM_OFF);
    lv_roller_set_selected(view.rollers[2], 99U, LV_ANIM_OFF);
    assert(fake_lvgl_roller_selected(view.rollers[0]) == 9U);
    assert(fake_lvgl_roller_selected(view.rollers[2]) == 5U);

    assert(lv_obj_send_event(
               view.timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.settings_count == 1U);
    assert(counts.settings_close_count == 0U);
    assert(view.settings_open);
    assert((fake_lvgl_flags(view.settings_overlay) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    assert_digits(&view, 2U, 5U, 0U, 0U);
    assert(strcmp(
               fake_lvgl_label_text(view.settings_hint),
               "Swipe digits to adjust") == 0);
    assert(fake_lvgl_live_object_count() == live_objects);
    assert(fake_lvgl_registered_callback_count() == registered_callbacks);
    assert_modal_input_never_begins_hold(&view, &counts);

    set_digits(&view, 0U, 0U, 0U, 1U);
    assert(fake_lvgl_roller_press_lost(
               view.rollers[3], 0U) == LV_RESULT_OK);
    assert(fake_lvgl_has_state(view.confirm, LV_STATE_DISABLED));
    assert(strcmp(
               fake_lvgl_label_text(view.settings_hint),
               "Set at least 1 second") == 0);

    assert(lv_obj_send_event(
               view.rollers[3], LV_EVENT_VALUE_CHANGED, NULL) ==
           LV_RESULT_OK);
    assert(counts.duration_count == 0U);
    assert(fake_lvgl_has_state(view.confirm, LV_STATE_DISABLED));
    assert(fake_lvgl_roller_press_lost(
               view.rollers[3], 1U) == LV_RESULT_OK);
    assert(!fake_lvgl_has_state(view.confirm, LV_STATE_DISABLED));
    assert(strcmp(
               fake_lvgl_label_text(view.settings_hint),
               "Swipe digits to adjust") == 0);
    assert(counts.duration_count == 0U);
    assert(lv_obj_send_event(
               view.confirm, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.duration_count == 1U);
    assert(counts.duration_phase == 0U);
    assert(counts.duration_seconds == 1U);
    assert(counts.settings_close_count == 1U);
    assert(!view.settings_open);
    assert((fake_lvgl_flags(view.settings_overlay) &
            LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_live_object_count() == live_objects);
    assert(fake_lvgl_registered_callback_count() == registered_callbacks);

    state.duration_seconds = 5999U;
    state.remaining_seconds = 5999U;
    pomodoro_view_update(&view, &state);
    assert(lv_obj_send_event(
               view.timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.settings_count == 2U);
    assert_digits(&view, 9U, 9U, 5U, 9U);
    assert(fake_lvgl_roller_release(
               view.rollers[3], 9U) == LV_RESULT_OK);
    assert(lv_obj_send_event(
               view.confirm, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.duration_count == 2U);
    assert(counts.duration_seconds == 5999U);
    assert(counts.settings_close_count == 2U);

    state.duration_seconds = 300U;
    state.remaining_seconds = 300U;
    state.phase = 1U;
    pomodoro_view_update(&view, &state);
    assert(lv_obj_send_event(
               view.timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.settings_count == 3U);
    assert_digits(&view, 0U, 5U, 0U, 0U);
    assert(fake_lvgl_bg_color(view.confirm) == 0x66E3FFU);
    for (size_t index = 0U; index < 4U; ++index) {
        assert(fake_lvgl_bg_color(view.rollers[index]) == 0x66E3FFU);
    }
    const uint32_t duration_count = counts.duration_count;
    assert(lv_obj_send_event(
               view.cancel, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(counts.duration_count == duration_count);
    assert(counts.settings_close_count == 3U);
    assert(!view.settings_open);
    assert(fake_lvgl_live_object_count() == live_objects);
    assert(fake_lvgl_registered_callback_count() == registered_callbacks);

    assert(lv_obj_send_event(
               view.timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(view.settings_open);
    pomodoro_view_destroy(&view);
    assert(view.surface == NULL);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);
    lv_obj_delete(parent);
    fake_lvgl_reset();
}

static uint32_t owner_create_count(void)
{
    fake_lvgl_reset();
    callback_counts_t counts = {0};
    pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
    pomodoro_view_t view = {0};
    lv_obj_t *parent = lv_obj_create(NULL);
    assert(parent != NULL);
    assert(pomodoro_view_create(&view, parent, &view_callbacks));
    const uint32_t create_count = fake_lvgl_live_object_count() - 1U;
    pomodoro_view_destroy(&view);
    lv_obj_delete(parent);
    fake_lvgl_reset();
    return create_count;
}

static void test_every_owner_create_failure_is_retryable(void)
{
    const uint32_t create_count = owner_create_count();
    assert(create_count > 0U);
    for (uint32_t boundary = 0U; boundary < create_count; ++boundary) {
        fake_lvgl_reset();
        callback_counts_t counts = {0};
        pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
        pomodoro_view_t view = {0};
        lv_obj_t *parent = lv_obj_create(NULL);
        assert(parent != NULL);

        fake_lvgl_fail_create_after(boundary);
        assert(!pomodoro_view_create(&view, parent, &view_callbacks));
        assert(view.surface == NULL);
        assert(fake_lvgl_live_object_count() == 1U);
        assert(fake_lvgl_registered_callback_count() == 0U);

        assert(pomodoro_view_create(&view, parent, &view_callbacks));
        pomodoro_view_destroy(&view);
        assert(fake_lvgl_live_object_count() == 1U);
        assert(fake_lvgl_registered_callback_count() == 0U);
        lv_obj_delete(parent);
    }
    fake_lvgl_reset();
}

static void assert_no_hold_events(lv_obj_t *object)
{
    assert(fake_lvgl_event_count(object, LV_EVENT_PRESSED) == 0U);
    assert(fake_lvgl_event_count(object, LV_EVENT_RELEASED) == 0U);
    assert(fake_lvgl_event_count(object, LV_EVENT_PRESS_LOST) == 0U);
    assert(fake_lvgl_event_count(object, LV_EVENT_INDEV_RESET) == 0U);
    assert(fake_lvgl_event_count(object, LV_EVENT_CANCEL) == 0U);
}

static void test_every_legacy_failure_clears_parent_and_retries(void)
{
    const uint32_t create_count = owner_create_count();
    for (uint32_t boundary = 0U; boundary < create_count; ++boundary) {
        fake_lvgl_reset();
        callback_counts_t counts = {0};
        pomodoro_view_callbacks_t view_callbacks = callbacks(&counts);
        app_ui_pomodoro_state_t state = focus_state();
        lv_obj_t *old_parent = lv_obj_create(NULL);
        lv_obj_t *next_parent = lv_obj_create(NULL);
        assert(old_parent != NULL);
        assert(next_parent != NULL);
        assert(pomodoro_view_render(
            old_parent, &state, false, &view_callbacks));
        assert(fake_lvgl_event_count(
                   old_parent, LV_EVENT_PRESSED) == 1U);

        fake_lvgl_fail_create_after(boundary);
        assert(!pomodoro_view_render(
            next_parent, &state, false, &view_callbacks));
        assert_no_hold_events(old_parent);
        assert_no_hold_events(next_parent);
        assert(fake_lvgl_live_object_count() == 2U);
        assert(fake_lvgl_registered_callback_count() == 0U);
        assert(lv_obj_send_event(
                   old_parent, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
        assert(lv_obj_send_event(
                   next_parent, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
        assert(counts.hold_begin_count == 0U);
        pomodoro_view_stop();
        assert_no_hold_events(old_parent);
        assert_no_hold_events(next_parent);
        assert(fake_lvgl_live_object_count() == 2U);
        assert(fake_lvgl_registered_callback_count() == 0U);

        assert(pomodoro_view_render(
            next_parent, &state, false, &view_callbacks));
        assert(lv_obj_send_event(
                   next_parent, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
        assert(counts.hold_begin_count == 1U);
        pomodoro_view_stop();
        assert_no_hold_events(next_parent);
        assert(fake_lvgl_live_object_count() == 2U);
        assert(fake_lvgl_registered_callback_count() == 0U);
        lv_obj_delete(old_parent);
        lv_obj_delete(next_parent);
    }
    fake_lvgl_reset();
}

static void test_fake_async_is_deferred_and_cancellable(void)
{
    fake_lvgl_reset();
    async_probe_t probe = {.alive = true};

    assert(lv_async_call(async_probe_cb, &probe) == LV_RESULT_OK);
    assert(probe.calls == 0U);
    assert(fake_lvgl_pending_async_count() == 1U);
    fake_lvgl_drain_async();
    assert(probe.calls == 1U);
    assert(probe.stale_calls == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);

    assert(lv_async_call(async_probe_cb, &probe) == LV_RESULT_OK);
    probe.alive = false;
    assert(fake_lvgl_cancel_async(async_probe_cb, &probe) == 1U);
    fake_lvgl_drain_async();
    assert(probe.calls == 1U);
    assert(probe.stale_calls == 0U);

    probe.alive = true;
    assert(lv_async_call(async_probe_cb, &probe) == LV_RESULT_OK);
    assert(fake_lvgl_pending_async_count() == 1U);
    fake_lvgl_reset();
    probe.alive = false;
    fake_lvgl_drain_async();
    assert(probe.calls == 1U);
    assert(probe.stale_calls == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);
}

static void test_fake_delete_matches_parent_first_lvgl_order(void)
{
    fake_lvgl_reset();
    s_delete_sequence = 0U;
    s_parent_delete_order = 0U;
    s_child_delete_order = 0U;
    lv_obj_t *parent = lv_obj_create(NULL);
    lv_obj_t *child = lv_obj_create(parent);
    assert(parent != NULL);
    assert(child != NULL);
    lv_obj_add_event_cb(
        parent, parent_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(
        child, child_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_delete(parent);
    assert(s_parent_delete_order == 1U);
    assert(s_child_delete_order == 2U);
    assert(fake_lvgl_live_object_count() == 0U);
    assert(fake_lvgl_registered_callback_count() == 0U);
    fake_lvgl_reset();
}

int main(void)
{
    test_face_updates_in_place();
    test_settings_overlay_is_persistent_and_hidden();
    test_settings_digits_validation_and_lifecycle();
    test_every_owner_create_failure_is_retryable();
    test_every_legacy_failure_clears_parent_and_retries();
    test_fake_async_is_deferred_and_cancellable();
    test_fake_delete_matches_parent_first_lvgl_order();
    puts("EEBADGE_POMODORO_VIEW_OK snapshots=120 persistent=1");
    return 0;
}
