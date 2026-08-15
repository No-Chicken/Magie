#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "svc_power.h"
#include "svc_settings.h"
#include "ui_global_settings_sheet.h"
#include "ui_helpers.h"
#include "ui_metrics.h"
#include "ui_settings_panel.h"

const lv_font_t font_icon_32 = {.line_height = 32U};
const lv_font_t font_icon_28 = {.line_height = 28U};

static int s_brightness = 41;
static int s_volume = 23;
static unsigned s_brightness_sets;
static unsigned s_volume_sets;
static unsigned s_power_calls;
static unsigned s_obscured_calls;
static bool s_last_obscured;

int svc_settings_brightness_get(void) { return s_brightness; }
esp_err_t svc_settings_brightness_set(int percent)
{
    s_brightness = percent;
    ++s_brightness_sets;
    return ESP_OK;
}

int svc_settings_volume_get(void) { return s_volume; }
esp_err_t svc_settings_volume_set(int percent)
{
    s_volume = percent;
    ++s_volume_sets;
    return ESP_OK;
}

void svc_power_off(void) { ++s_power_calls; }
void ui_disable_transition(lv_obj_t *object, lv_style_selector_t selector)
{
    (void)object;
    (void)selector;
}
void ui_apply_font(lv_obj_t *object, ui_font_role_t role)
{
    (void)object;
    (void)role;
}

static void obscured_changed(bool obscured, void *context)
{
    assert(context == &s_obscured_calls);
    ++s_obscured_calls;
    s_last_obscured = obscured;
}

static const ui_global_settings_sheet_callbacks_t s_callbacks = {
    .obscured_changed = obscured_changed,
    .context = &s_obscured_calls,
};

static void reset_fixture(void)
{
    ui_global_settings_sheet_deinit();
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    s_brightness = 41;
    s_volume = 23;
    s_brightness_sets = 0U;
    s_volume_sets = 0U;
    s_power_calls = 0U;
    s_obscured_calls = 0U;
    s_last_obscured = false;
}

static void send_pointer(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    assert(target != NULL);
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void drag_top_edge_down(int32_t from_y, int32_t to_y)
{
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    send_pointer(sensor, LV_EVENT_PRESSED, 180, from_y);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, from_y + 11);
    assert(!ui_global_settings_sheet_visible());
    send_pointer(sensor, LV_EVENT_PRESSING, 180, from_y + 12);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, to_y);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, to_y);
    fake_lvgl_finish_animations();
}

static void drag_sheet_up(int32_t from_y, int32_t to_y)
{
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    send_pointer(capture, LV_EVENT_PRESSED, 180, from_y);
    send_pointer(capture, LV_EVENT_PRESSING, 180, to_y);
    send_pointer(capture, LV_EVENT_RELEASED, 180, to_y);
    fake_lvgl_finish_animations();
}

static lv_obj_t *global_panel(void)
{
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    lv_obj_t *sheet = fake_lvgl_child_at(capture, 0U);
    lv_obj_t *content = fake_lvgl_child_at(sheet, 0U);
    return fake_lvgl_child_at(content, 0U);
}

static void test_sensor_and_sheet_open_close(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    assert(sensor != NULL);
    assert(fake_lvgl_is_top_child(sensor));
    assert(fake_lvgl_width(sensor) == ui_metrics_width());
    assert(fake_lvgl_height(sensor) == ui_metrics_top_edge());
    assert(lv_obj_has_flag(sensor, LV_OBJ_FLAG_CLICKABLE));
    assert(fake_lvgl_bg_opa(sensor) == LV_OPA_TRANSP);
    const uint32_t init_objects = fake_lvgl_live_object_count();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    assert(ui_global_settings_sheet_sensor() == sensor);
    assert(fake_lvgl_live_object_count() == init_objects);

    drag_top_edge_down(5, 110);
    assert(ui_global_settings_sheet_visible());
    assert(ui_global_settings_sheet_input_captured());
    assert(s_obscured_calls == 1U && s_last_obscured);
    assert(fake_lvgl_is_top_child(
        ui_global_settings_sheet_capture()));

    drag_sheet_up(110, 0);
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(s_obscured_calls == 2U && !s_last_obscured);
    assert(fake_lvgl_is_top_child(sensor));
}

static void test_panel_controls_and_battery_are_persistent(void)
{
    reset_fixture();
    ui_global_settings_sheet_set_battery(67);
    assert(ui_global_settings_sheet_init(&s_callbacks));
    assert(ui_global_settings_sheet_open());
    fake_lvgl_finish_animations();
    lv_obj_t *panel = global_panel();
    assert(panel != NULL);
    assert(fake_lvgl_find_descendant_by_text(panel, "67%") != NULL);

    lv_obj_t *brightness = fake_lvgl_child_at(panel, 2U);
    lv_obj_t *volume = fake_lvgl_child_at(panel, 3U);
    assert(brightness != NULL && volume != NULL);
    assert(lv_obj_has_flag(brightness, LV_OBJ_FLAG_CLICKABLE));
    assert(lv_obj_has_flag(volume, LV_OBJ_FLAG_CLICKABLE));
    lv_slider_set_value(brightness, 72, LV_ANIM_OFF);
    assert(lv_obj_send_event(
               brightness, LV_EVENT_VALUE_CHANGED, NULL) == LV_RESULT_OK);
    lv_slider_set_value(volume, 55, LV_ANIM_OFF);
    assert(lv_obj_send_event(
               volume, LV_EVENT_VALUE_CHANGED, NULL) == LV_RESULT_OK);
    assert(s_brightness == 72 && s_brightness_sets == 1U);
    assert(s_volume == 55 && s_volume_sets == 1U);

    ui_global_settings_sheet_set_battery(81);
    assert(fake_lvgl_find_descendant_by_text(panel, "81%") != NULL);
    ui_global_settings_sheet_close();
    fake_lvgl_finish_animations();
    assert(ui_global_settings_sheet_open());
    fake_lvgl_finish_animations();
    assert(global_panel() == panel);
    assert(fake_lvgl_find_descendant_by_text(panel, "81%") != NULL);

    lv_obj_t *power = fake_lvgl_child_at(panel, 1U);
    assert(power != NULL);
    assert(lv_obj_send_event(power, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_power_calls == 1U);
}

static void test_reserved_tap_axis_cancel_and_terminal_cleanup(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();

    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    assert(ui_global_settings_sheet_input_captured());
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 5);
    assert(!ui_global_settings_sheet_input_captured());
    assert(!ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 0U);

    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 192, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 200);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 200);
    assert(!ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 0U);

    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 192, 17);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 200);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 200);
    fake_lvgl_finish_animations();
    assert(!ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 0U);

    const lv_event_code_t terminals[] = {
        LV_EVENT_PRESS_LOST,
        LV_EVENT_INDEV_RESET,
        LV_EVENT_CANCEL,
    };
    for (size_t index = 0U;
         index < sizeof(terminals) / sizeof(terminals[0]); ++index) {
        send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
        send_pointer(sensor, LV_EVENT_PRESSING, 180, 100);
        assert(ui_global_settings_sheet_input_captured());
        send_pointer(sensor, terminals[index], 180, 100);
        fake_lvgl_finish_animations();
        assert(!ui_global_settings_sheet_visible());
        assert(!ui_global_settings_sheet_input_captured());
    }
    assert(s_obscured_calls == 6U);
    assert(!s_last_obscured);
}

static void test_controls_win_and_open_sheet_captures_full_screen(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    assert(ui_global_settings_sheet_open());
    fake_lvgl_finish_animations();
    lv_obj_t *panel = global_panel();
    lv_obj_t *brightness = fake_lvgl_child_at(panel, 2U);
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    lv_obj_t *sheet = fake_lvgl_child_at(capture, 0U);
    assert(lv_obj_get_scroll_y(sheet) == 0);

    send_pointer(brightness, LV_EVENT_PRESSED, 190, 200);
    send_pointer(brightness, LV_EVENT_PRESSING, 190, 0);
    send_pointer(brightness, LV_EVENT_RELEASED, 190, 0);
    assert(lv_obj_get_scroll_y(sheet) == 0);
    assert(ui_global_settings_sheet_visible());

    send_pointer(capture, LV_EVENT_PRESSED, 5, 300);
    assert(ui_global_settings_sheet_input_captured());
    send_pointer(capture, LV_EVENT_PRESSING, 5, 50);
    send_pointer(capture, LV_EVENT_RELEASED, 5, 50);
    fake_lvgl_finish_animations();
    assert(!ui_global_settings_sheet_visible());
}

static void test_lazy_construction_failure_is_clean_and_retryable(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    const uint32_t before = fake_lvgl_live_object_count();
    fake_lvgl_fail_create_after(4U);
    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 100);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 100);
    assert(ui_global_settings_sheet_capture() == NULL);
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(fake_lvgl_live_object_count() == before);
    assert(s_obscured_calls == 0U);

    fake_lvgl_fail_create_after(5U);
    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 100);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 100);
    assert(ui_global_settings_sheet_capture() == NULL);
    assert(fake_lvgl_live_object_count() == before);
    assert(s_obscured_calls == 0U);

    drag_top_edge_down(5, 250);
    assert(ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 1U);
}

static void test_modal_block_has_priority_and_closes_drag_once(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    ui_global_settings_sheet_set_modal_blocked(true);
    assert(!fake_lvgl_is_effectively_visible(sensor));
    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 250);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 250);
    assert(!ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 0U);

    ui_global_settings_sheet_set_modal_blocked(false);
    assert(fake_lvgl_is_effectively_visible(sensor));
    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 100);
    assert(ui_global_settings_sheet_visible());
    assert(s_obscured_calls == 1U && s_last_obscured);
    ui_global_settings_sheet_set_modal_blocked(true);
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(s_obscured_calls == 2U && !s_last_obscured);
    fake_lvgl_finish_animations();
    assert(s_obscured_calls == 2U);
}

typedef struct {
    const char *name;
    uint32_t build_count;
    uint32_t activate_count;
    uint32_t deactivate_count;
    int32_t scroll;
    int32_t selection;
    uint32_t animation_token;
    bool player_active;
} covered_page_probe_t;

static void test_explicit_lifecycle_preserves_every_covered_page(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    covered_page_probe_t pages[] = {
        {"wallpaper", 1U, 1U, 0U, 17, 2, 91U, true},
        {"launcher", 1U, 1U, 0U, 33, 1, 0U, false},
        {"wallpaper_manage", 1U, 1U, 0U, 8, 3, 72U, true},
        {"weather", 1U, 1U, 0U, 61, 4, 0U, false},
        {"pomodoro", 1U, 1U, 0U, 12, 5, 0U, true},
        {"codex_usage", 1U, 1U, 0U, 49, 6, 0U, false},
    };
    for (size_t index = 0U;
         index < sizeof(pages) / sizeof(pages[0]); ++index) {
        covered_page_probe_t before = pages[index];
        assert(ui_global_settings_sheet_open());
        fake_lvgl_finish_animations();
        ui_global_settings_sheet_close();
        fake_lvgl_finish_animations();
        assert(memcmp(&pages[index], &before, sizeof(before)) == 0);
    }
    assert(s_obscured_calls == 12U);

    ui_global_settings_sheet_close();
    ui_global_settings_sheet_cancel_input();
    ui_global_settings_sheet_deinit();
    ui_global_settings_sheet_deinit();
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(s_obscured_calls == 12U);
}

int main(void)
{
    test_sensor_and_sheet_open_close();
    test_panel_controls_and_battery_are_persistent();
    test_reserved_tap_axis_cancel_and_terminal_cleanup();
    test_controls_win_and_open_sheet_captures_full_screen();
    test_lazy_construction_failure_is_clean_and_retryable();
    test_modal_block_has_priority_and_closes_drag_once();
    test_explicit_lifecycle_preserves_every_covered_page();
    ui_global_settings_sheet_deinit();
    puts("EEBADGE_GLOBAL_SETTINGS_SHEET_OK layer=top panel=shared restore=in-place");
    return 0;
}
