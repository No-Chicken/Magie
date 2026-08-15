#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_pm.h"
#include "svc_power.h"
#include "svc_settings.h"
#include "ui_global_settings_sheet.h"
#include "ui_helpers.h"
#include "ui_metrics.h"
#include "ui_page_lifecycle.h"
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

static void release_top_edge_down_without_settling(
    int32_t from_y, int32_t to_y)
{
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    send_pointer(sensor, LV_EVENT_PRESSED, 180, from_y);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, from_y + 12);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, to_y);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, to_y);
    assert(fake_lvgl_active_animation_count() > 0U);
}

static void release_sheet_up_without_settling(
    int32_t from_y, int32_t to_y)
{
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    send_pointer(capture, LV_EVENT_PRESSED, 180, from_y);
    send_pointer(capture, LV_EVENT_PRESSING, 180, to_y);
    send_pointer(capture, LV_EVENT_RELEASED, 180, to_y);
    assert(fake_lvgl_active_animation_count() > 0U);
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

static void test_top_edge_minus_one_owns_settings(void)
{
    reset_fixture();
    assert(ui_global_settings_sheet_init(&s_callbacks));
    lv_obj_t *const sensor = ui_global_settings_sheet_sensor();
    const int32_t top_edge = ui_metrics_top_edge();
    send_pointer(sensor, LV_EVENT_PRESSED, 180, top_edge - 1);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, top_edge - 1 + 12);
    assert(ui_global_settings_sheet_visible());
    ui_global_settings_sheet_deinit();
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
    uint32_t build_count;
    uint32_t destroy_count;
    uint32_t activate_count;
    uint32_t deactivate_count;
    uint32_t state_value;
    lv_obj_t *screen;
} covered_page_probe_t;

typedef enum {
    COVERED_LAUNCHER = 0,
    COVERED_WALLPAPER,
    COVERED_WEATHER,
    COVERED_POMODORO,
    COVERED_CODEX_USAGE,
    COVERED_PAGE_COUNT,
} covered_page_index_t;

static covered_page_probe_t s_page_probes[COVERED_PAGE_COUNT];

#define DEFINE_PROBE_PAGE(symbol, page_index, page_name)                 \
    static void symbol##_build(lv_obj_t *screen)                         \
    {                                                                    \
        ++s_page_probes[page_index].build_count;                         \
        s_page_probes[page_index].screen = screen;                       \
    }                                                                    \
    static void symbol##_destroy(void)                                   \
    {                                                                    \
        ++s_page_probes[page_index].destroy_count;                       \
        s_page_probes[page_index].screen = NULL;                         \
    }                                                                    \
    static const lv_lib_pm_page_t symbol = {                             \
        .name = page_name,                                               \
        .build = symbol##_build,                                         \
        .destroy = symbol##_destroy,                                     \
    }

DEFINE_PROBE_PAGE(s_launcher_page, COVERED_LAUNCHER, "launcher");
DEFINE_PROBE_PAGE(s_wallpaper_page, COVERED_WALLPAPER, "wallpaper");
DEFINE_PROBE_PAGE(s_weather_page, COVERED_WEATHER, "weather");
DEFINE_PROBE_PAGE(s_pomodoro_page, COVERED_POMODORO, "pomodoro");
DEFINE_PROBE_PAGE(
    s_codex_usage_page, COVERED_CODEX_USAGE, "codex_usage");

static bool probe_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

static void probe_state(const app_ui_msg_t *message)
{
    assert(message != NULL);
    covered_page_index_t index = COVERED_PAGE_COUNT;
    switch (message->app_id) {
    case APP_ID_WALLPAPER:
        assert(message->type == APP_UI_STATE_WALLPAPER);
        index = COVERED_WALLPAPER;
        break;
    case APP_ID_WEATHER:
        assert(message->type == APP_UI_STATE_WEATHER);
        index = COVERED_WEATHER;
        break;
    case APP_ID_POMODORO:
        assert(message->type == APP_UI_STATE_POMODORO);
        index = COVERED_POMODORO;
        break;
    case APP_ID_CODEX_USAGE:
        assert(message->type == APP_UI_STATE_CODEX_USAGE);
        index = COVERED_CODEX_USAGE;
        break;
    default:
        assert(false);
    }
    s_page_probes[index].state_value = message->sequence;
}

#define DEFINE_PROBE_APP(symbol, app_identifier, page_symbol, page_index) \
    static void symbol##_activate(void)                                  \
    {                                                                    \
        ++s_page_probes[page_index].activate_count;                      \
    }                                                                    \
    static void symbol##_deactivate(void)                                \
    {                                                                    \
        ++s_page_probes[page_index].deactivate_count;                    \
    }                                                                    \
    static const ui_app_descriptor_t symbol = {                          \
        .app_id = app_identifier,                                        \
        .display_name = #symbol,                                         \
        .page = &page_symbol,                                            \
        .render_launcher_icon = probe_icon,                              \
        .on_state = probe_state,                                         \
        .activate = symbol##_activate,                                   \
        .deactivate = symbol##_deactivate,                               \
    }

DEFINE_PROBE_APP(
    s_wallpaper_app, APP_ID_WALLPAPER, s_wallpaper_page,
    COVERED_WALLPAPER);
DEFINE_PROBE_APP(
    s_weather_app, APP_ID_WEATHER, s_weather_page, COVERED_WEATHER);
DEFINE_PROBE_APP(
    s_pomodoro_app, APP_ID_POMODORO, s_pomodoro_page,
    COVERED_POMODORO);
DEFINE_PROBE_APP(
    s_codex_usage_app, APP_ID_CODEX_USAGE, s_codex_usage_page,
    COVERED_CODEX_USAGE);

typedef struct {
    covered_page_index_t index;
    app_id_t app_id;
    app_ui_state_type_t state_type;
    const ui_app_descriptor_t *descriptor;
} covered_app_case_t;

static const covered_app_case_t s_covered_apps[] = {
    {COVERED_WALLPAPER, APP_ID_WALLPAPER,
     APP_UI_STATE_WALLPAPER, &s_wallpaper_app},
    {COVERED_WEATHER, APP_ID_WEATHER,
     APP_UI_STATE_WEATHER, &s_weather_app},
    {COVERED_POMODORO, APP_ID_POMODORO,
     APP_UI_STATE_POMODORO, &s_pomodoro_app},
    {COVERED_CODEX_USAGE, APP_ID_CODEX_USAGE,
     APP_UI_STATE_CODEX_USAGE, &s_codex_usage_app},
};

static const char *const s_covered_page_names[COVERED_PAGE_COUNT] = {
    [COVERED_LAUNCHER] = "launcher",
    [COVERED_WALLPAPER] = "wallpaper",
    [COVERED_WEATHER] = "weather",
    [COVERED_POMODORO] = "pomodoro",
    [COVERED_CODEX_USAGE] = "codex_usage",
};

static const lv_lib_pm_page_t *const
s_covered_pages[COVERED_PAGE_COUNT] = {
    [COVERED_LAUNCHER] = &s_launcher_page,
    [COVERED_WALLPAPER] = &s_wallpaper_page,
    [COVERED_WEATHER] = &s_weather_page,
    [COVERED_POMODORO] = &s_pomodoro_page,
    [COVERED_CODEX_USAGE] = &s_codex_usage_page,
};

static void launcher_will_leave(void)
{
    ++s_page_probes[COVERED_LAUNCHER].deactivate_count;
}

static void launcher_did_enter(void)
{
    ++s_page_probes[COVERED_LAUNCHER].activate_count;
}

static void launcher_did_hide(void) {}

static const ui_page_lifecycle_resident_t s_launcher_lifecycle = {
    .page_name = "launcher",
    .will_leave = launcher_will_leave,
    .did_enter = launcher_did_enter,
};

static void global_page_will_leave(const char *page_name, void *context)
{
    assert(page_name != NULL);
    assert(context == s_page_probes);
    ui_global_settings_sheet_close();
}

static void test_explicit_lifecycle_preserves_every_covered_page(void)
{
    reset_fixture();
    memset(s_page_probes, 0, sizeof(s_page_probes));
    lv_lib_pm_init();
    app_registry_init();
    for (size_t index = 0U; index < COVERED_PAGE_COUNT; ++index) {
        assert(lv_lib_pm_register(s_covered_pages[index]) == ESP_OK);
    }
    for (size_t index = 0U;
         index < sizeof(s_covered_apps) / sizeof(s_covered_apps[0]);
         ++index) {
        assert(app_registry_register(
                   s_covered_apps[index].descriptor) == ESP_OK);
    }
    ui_page_lifecycle_install(&s_launcher_lifecycle);
    const ui_page_lifecycle_global_t global = {
        .will_leave = global_page_will_leave,
        .did_enter = NULL,
        .context = s_page_probes,
    };
    ui_page_lifecycle_install_global(&global);
    assert(lv_lib_pm_set_resident_root(
               "launcher", launcher_did_hide) == ESP_OK);
    assert(ui_global_settings_sheet_init(&s_callbacks));

    for (size_t index = 0U; index < COVERED_PAGE_COUNT; ++index) {
        assert(lv_lib_pm_goto_direct(
                   s_covered_page_names[index]) == ESP_OK);
        fake_lvgl_finish_animations();
        fake_lvgl_fire_timers();
        if (index != COVERED_LAUNCHER) {
            const covered_app_case_t *app_case = NULL;
            for (size_t app_index = 0U;
                 app_index < sizeof(s_covered_apps) /
                                 sizeof(s_covered_apps[0]);
                 ++app_index) {
                if (s_covered_apps[app_index].index == index) {
                    app_case = &s_covered_apps[app_index];
                    break;
                }
            }
            assert(app_case != NULL);
            app_ui_msg_t state = APP_UI_MSG_INITIALIZER(
                app_case->app_id, app_case->state_type);
            state.sequence = 0xA500U + (uint32_t)index;
            assert(app_registry_route_state(&state));
        }

        char current_name[24];
        (void)snprintf(current_name, sizeof(current_name), "%s",
                       lv_lib_pm_current());
        lv_obj_t *const screen_before = lv_screen_active();
        const covered_page_probe_t before = s_page_probes[index];
        lv_obj_set_x(screen_before, 7 + (int32_t)index);

        drag_top_edge_down(5, 110);
        fake_lvgl_finish_animations();
        assert(ui_global_settings_sheet_visible());
        drag_sheet_up(110, 0);
        fake_lvgl_finish_animations();
        assert(strcmp(lv_lib_pm_current(), current_name) == 0);
        assert(lv_screen_active() == screen_before);
        assert(s_page_probes[index].screen == before.screen);
        assert(s_page_probes[index].build_count == before.build_count);
        assert(s_page_probes[index].destroy_count == before.destroy_count);
        assert(s_page_probes[index].activate_count == before.activate_count);
        assert(s_page_probes[index].deactivate_count ==
               before.deactivate_count);
        assert(s_page_probes[index].state_value == before.state_value);
        assert(lv_obj_get_x(screen_before) == 7 + (int32_t)index);
    }

    ui_global_settings_sheet_deinit();
}

static void test_navigation_during_sheet_settle_closes_and_restores_owner(void)
{
    reset_fixture();
    memset(s_page_probes, 0, sizeof(s_page_probes));
    lv_lib_pm_init();
    app_registry_init();
    assert(lv_lib_pm_register(&s_wallpaper_page) == ESP_OK);
    assert(lv_lib_pm_register(&s_weather_page) == ESP_OK);
    assert(lv_lib_pm_register(&s_pomodoro_page) == ESP_OK);
    assert(lv_lib_pm_register(&s_codex_usage_page) == ESP_OK);
    assert(app_registry_register(&s_weather_app) == ESP_OK);
    assert(app_registry_register(&s_pomodoro_app) == ESP_OK);
    assert(app_registry_register(&s_codex_usage_app) == ESP_OK);
    const ui_page_lifecycle_global_t global = {
        .will_leave = global_page_will_leave,
        .did_enter = NULL,
        .context = s_page_probes,
    };
    ui_page_lifecycle_install_global(&global);
    assert(ui_global_settings_sheet_init(&s_callbacks));

    assert(lv_lib_pm_goto_direct("weather") == ESP_OK);
    const uint32_t weather_build =
        s_page_probes[COVERED_WEATHER].build_count;
    const uint32_t weather_activate =
        s_page_probes[COVERED_WEATHER].activate_count;
    release_top_edge_down_without_settling(5, 110);
    assert(ui_global_settings_sheet_visible());
    assert(ui_global_settings_sheet_input_captured());
    assert(lv_lib_pm_goto_direct("pomodoro") == ESP_OK);
    fake_lvgl_finish_animations();
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "pomodoro") == 0);
    assert(s_page_probes[COVERED_WEATHER].build_count == weather_build);
    assert(s_page_probes[COVERED_WEATHER].activate_count ==
           weather_activate);
    assert(s_page_probes[COVERED_WEATHER].deactivate_count == 1U);
    assert(s_page_probes[COVERED_POMODORO].build_count == 1U);
    assert(s_page_probes[COVERED_POMODORO].activate_count == 1U);
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(fake_lvgl_is_effectively_visible(
        ui_global_settings_sheet_sensor()));

    assert(ui_global_settings_sheet_open());
    fake_lvgl_finish_animations();
    const uint32_t pomodoro_build =
        s_page_probes[COVERED_POMODORO].build_count;
    const uint32_t pomodoro_activate =
        s_page_probes[COVERED_POMODORO].activate_count;
    release_sheet_up_without_settling(110, 0);
    assert(ui_global_settings_sheet_visible());
    assert(lv_lib_pm_goto_direct("codex_usage") == ESP_OK);
    fake_lvgl_finish_animations();
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "codex_usage") == 0);
    assert(s_page_probes[COVERED_POMODORO].build_count == pomodoro_build);
    assert(s_page_probes[COVERED_POMODORO].activate_count ==
           pomodoro_activate);
    assert(s_page_probes[COVERED_POMODORO].deactivate_count == 1U);
    assert(s_page_probes[COVERED_CODEX_USAGE].build_count == 1U);
    assert(s_page_probes[COVERED_CODEX_USAGE].activate_count == 1U);
    assert(!ui_global_settings_sheet_visible());
    assert(!ui_global_settings_sheet_input_captured());
    assert(fake_lvgl_is_effectively_visible(
        ui_global_settings_sheet_sensor()));
    assert(s_last_obscured == false);
}

int main(void)
{
    test_sensor_and_sheet_open_close();
    test_top_edge_minus_one_owns_settings();
    test_panel_controls_and_battery_are_persistent();
    test_reserved_tap_axis_cancel_and_terminal_cleanup();
    test_controls_win_and_open_sheet_captures_full_screen();
    test_lazy_construction_failure_is_clean_and_retryable();
    test_modal_block_has_priority_and_closes_drag_once();
    test_explicit_lifecycle_preserves_every_covered_page();
    test_navigation_during_sheet_settle_closes_and_restores_owner();
    ui_global_settings_sheet_deinit();
    puts("EEBADGE_GLOBAL_SETTINGS_SHEET_OK layer=top panel=shared restore=in-place");
    return 0;
}
