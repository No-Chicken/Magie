#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_animation.h"
#include "lv_lib_sheet.h"
#include "page_transition.h"
#include "ui_page_home.h"
#include "ui_page_home_panel.h"
#include "ui_page_home_wallpaper.h"
#include "ui_page_launcher.h"
#include "ui_wallpaper_rebind_modal.h"

const lv_font_t eepaki_font_22 = { .line_height = 22U };

static lv_obj_t *s_panel_control;
static uint32_t s_wallpaper_moves;
static int8_t s_last_wallpaper_direction;
static bool s_wallpaper_locked;
static bool s_wallpaper_build_result;
static bool s_obscured_trace[32];
static size_t s_obscured_trace_count;
static lv_lib_sheet_state_t s_sheet_state_trace[32];
static size_t s_sheet_state_trace_count;
static bool s_modal_visible;
static bool s_transition_active;
static uint32_t s_push_count;
static uint32_t s_pop_count;
static uint32_t s_root_count;
static const char *s_last_page;
static lv_lib_pm_transition_t s_last_transition;
static esp_err_t s_push_result = ESP_OK;
static esp_err_t s_pop_result = ESP_OK;
static esp_err_t s_root_result = ESP_OK;
static size_t s_app_count;

static const lv_lib_pm_page_t s_app_page_one = {
    .name = "app-one",
};
static const lv_lib_pm_page_t s_app_page_two = {
    .name = "app-two",
};

static bool render_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

static const ui_app_descriptor_t s_apps[] = {
    {
        .app_id = APP_ID_WEATHER,
        .display_name = "One",
        .page = &s_app_page_one,
        .render_launcher_icon = render_icon,
    },
    {
        .app_id = APP_ID_POMODORO,
        .display_name = "Two",
        .page = &s_app_page_two,
        .render_launcher_icon = render_icon,
    },
};

void ui_style_screen(lv_obj_t *screen)
{
    assert(screen != NULL);
}

void ui_retranslate(lv_obj_t *screen)
{
    assert(screen != NULL);
}

void lv_lib_anim_fade_in(lv_obj_t *object, uint32_t duration_ms)
{
    assert(object != NULL);
    assert(duration_ms == 160U);
}

bool ui_page_home_wallpaper_build(lv_obj_t *screen)
{
    return screen != NULL && s_wallpaper_build_result;
}

void ui_page_home_wallpaper_destroy(void) {}

void ui_page_home_wallpaper_state(const app_ui_msg_t *message)
{
    (void)message;
}

bool ui_page_home_wallpaper_move(int8_t direction)
{
    ++s_wallpaper_moves;
    s_last_wallpaper_direction = direction;
    return true;
}

bool ui_page_home_wallpaper_input_locked(void)
{
    return s_wallpaper_locked;
}

void ui_page_home_wallpaper_set_obscured(bool obscured)
{
    assert(s_obscured_trace_count <
           sizeof(s_obscured_trace) / sizeof(s_obscured_trace[0]));
    s_obscured_trace[s_obscured_trace_count++] = obscured;
}

void ui_page_home_wallpaper_did_hide(void) {}

bool ui_wallpaper_rebind_modal_visible(void)
{
    return s_modal_visible;
}

lv_obj_t *ui_page_home_panel_create(lv_obj_t *sheet_content)
{
    lv_obj_t *panel = lv_obj_create(sheet_content);
    assert(panel != NULL);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_EVENT_BUBBLE);
    s_panel_control = lv_button_create(panel);
    assert(s_panel_control != NULL);
    lv_obj_add_flag(s_panel_control, LV_OBJ_FLAG_EVENT_BUBBLE);
    return panel;
}

void ui_page_home_panel_reset(void)
{
    s_panel_control = NULL;
}

bool lv_lib_pm_transition_active(void)
{
    return s_transition_active;
}

esp_err_t lv_lib_pm_push_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    ++s_push_count;
    s_last_page = name;
    s_last_transition = transition;
    return s_push_result;
}

esp_err_t lv_lib_pm_pop_ex(lv_lib_pm_transition_t transition)
{
    ++s_pop_count;
    s_last_transition = transition;
    return s_pop_result;
}

esp_err_t lv_lib_pm_goto_root_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    ++s_root_count;
    s_last_page = name;
    s_last_transition = transition;
    return s_root_result;
}

size_t app_registry_count(void)
{
    return s_app_count;
}

const ui_app_descriptor_t *app_registry_at(size_t index)
{
    return index < app_registry_count() ? &s_apps[index] : NULL;
}

static void reset_navigation_fakes(void)
{
    s_wallpaper_moves = 0U;
    s_last_wallpaper_direction = 0;
    s_wallpaper_locked = false;
    s_wallpaper_build_result = true;
    memset(s_obscured_trace, 0, sizeof(s_obscured_trace));
    s_obscured_trace_count = 0U;
    s_modal_visible = false;
    s_transition_active = false;
    s_push_count = 0U;
    s_pop_count = 0U;
    s_root_count = 0U;
    s_last_page = NULL;
    s_last_transition = LV_LIB_PM_TRANSITION_NONE;
    s_push_result = ESP_OK;
    s_pop_result = ESP_OK;
    s_root_result = ESP_OK;
    s_app_count = sizeof(s_apps) / sizeof(s_apps[0]);
}

static void send_pointer(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void trace_sheet_state(
    lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    assert(sheet != NULL);
    assert(s_sheet_state_trace_count <
           sizeof(s_sheet_state_trace) /
               sizeof(s_sheet_state_trace[0]));
    s_sheet_state_trace[s_sheet_state_trace_count++] = state;
}

static void assert_sheet_trace_is_dragging(void)
{
    assert(s_sheet_state_trace_count > 0U);
    for (size_t index = 0U;
         index < s_sheet_state_trace_count; ++index) {
        assert(s_sheet_state_trace[index] == LV_LIB_SHEET_DRAGGING);
    }
}

static void test_sheet_notifies_settled_only_after_release_animation(void)
{
    fake_lvgl_reset();
    memset(s_sheet_state_trace, 0, sizeof(s_sheet_state_trace));
    s_sheet_state_trace_count = 0U;

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    lv_obj_t *sheet = lv_lib_sheet_create(screen, 400);
    assert(sheet != NULL);
    lv_lib_sheet_set_state_cb(sheet, trace_sheet_state);
    lv_lib_sheet_set_open(sheet, true, false);
    assert(s_sheet_state_trace_count == 1U);
    assert(s_sheet_state_trace[0] == LV_LIB_SHEET_SETTLED_OPEN);
    s_sheet_state_trace_count = 0U;

    lv_lib_sheet_drag_begin(sheet, 200);
    assert(s_sheet_state_trace_count == 1U);
    assert_sheet_trace_is_dragging();

    lv_lib_sheet_drag_update(sheet, -200);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    assert(s_sheet_state_trace_count == 2U);
    assert_sheet_trace_is_dragging();

    lv_lib_sheet_drag_update(sheet, -50);
    assert(lv_obj_get_scroll_y(sheet) == 250);
    assert(s_sheet_state_trace_count == 3U);
    assert_sheet_trace_is_dragging();

    lv_lib_sheet_drag_end(sheet, false);
    assert(lv_lib_sheet_is_dragging(sheet));
    assert_sheet_trace_is_dragging();
    fake_lvgl_finish_animations();
    assert(!lv_lib_sheet_is_dragging(sheet));
    assert(!lv_lib_sheet_is_open(sheet));
    assert(s_sheet_state_trace_count >= 4U);
    for (size_t index = 0U;
         index + 1U < s_sheet_state_trace_count; ++index) {
        assert(s_sheet_state_trace[index] == LV_LIB_SHEET_DRAGGING);
    }
    assert(s_sheet_state_trace[s_sheet_state_trace_count - 1U] ==
           LV_LIB_SHEET_SETTLED_CLOSED);

    lv_obj_delete(screen);
}

static void test_sheet_membership_and_home_arena(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_navigation_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_home.build(screen);
    lv_obj_t *sheet = fake_lvgl_child_at(screen, 0U);
    assert(sheet != NULL);
    assert(fake_lvgl_height(sheet) == 400);
    assert(lv_obj_get_y(sheet) == 0);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    assert(!lv_obj_has_flag(sheet, LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_t *sheet_content = lv_lib_sheet_get_content(sheet);
    assert(sheet_content != NULL);
    assert(lv_obj_get_parent(lv_obj_get_parent(s_panel_control)) ==
           sheet_content);
    assert(fake_lvgl_child_at(sheet, 0U) == sheet_content);
    lv_obj_t *sheet_spacer = fake_lvgl_child_at(sheet, 1U);
    assert(sheet_spacer != NULL);
    assert(fake_lvgl_height(sheet_content) == 400);
    assert(lv_obj_get_y(sheet_content) == 0);
    assert(fake_lvgl_height(sheet_spacer) == 400);
    assert(lv_obj_get_y(sheet_spacer) == 400);
    lv_obj_scroll_to_y(sheet, -1, LV_ANIM_OFF);
    assert(lv_obj_get_scroll_y(sheet) == 0);
    lv_obj_scroll_to_y(sheet, 401, LV_ANIM_OFF);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    lv_obj_scroll_to_y(sheet, 400, LV_ANIM_OFF);
    assert(s_panel_control != NULL);
    assert(lv_lib_sheet_control_hit(sheet, s_panel_control));

    lv_obj_t *outside = lv_button_create(screen);
    assert(outside != NULL);
    assert(!lv_lib_sheet_control_hit(sheet, outside));

    lv_lib_sheet_set_open(sheet, true, false);
    assert(s_obscured_trace_count == 1U);
    assert(s_obscured_trace[0]);
    s_obscured_trace_count = 0U;

    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    assert(s_obscured_trace_count == 1U);
    assert(s_obscured_trace[0]);

    send_pointer(screen, LV_EVENT_PRESSING, 180, -200);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    assert(s_obscured_trace_count == 2U);
    assert(s_obscured_trace[1]);

    send_pointer(screen, LV_EVENT_PRESSING, 180, -50);
    assert(lv_obj_get_scroll_y(sheet) == 250);
    assert(s_obscured_trace_count == 3U);
    assert(s_obscured_trace[2]);

    const size_t trace_before_release = s_obscured_trace_count;
    send_pointer(screen, LV_EVENT_RELEASED, 180, -50);
    assert(lv_lib_sheet_is_dragging(sheet));
    assert(s_obscured_trace_count > trace_before_release);
    for (size_t index = trace_before_release;
         index < s_obscured_trace_count; ++index) {
        assert(s_obscured_trace[index]);
    }
    fake_lvgl_finish_animations();
    assert(!lv_lib_sheet_is_dragging(sheet));
    assert(!lv_lib_sheet_is_open(sheet));
    assert(s_obscured_trace_count > trace_before_release);
    assert(!s_obscured_trace[s_obscured_trace_count - 1U]);
    s_obscured_trace_count = 0U;

    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 191, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 191, 200);
    assert(s_wallpaper_moves == 0U);

    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 192, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 192, 200);
    assert(s_wallpaper_moves == 1U);
    assert(s_last_wallpaper_direction == -1);
    send_pointer(screen, LV_EVENT_RELEASED, 192, 200);
    assert(s_wallpaper_moves == 1U);

    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 378);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 378);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "launcher") == 0);
    assert(s_last_transition == LV_LIB_PM_TRANSITION_UP);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 378);
    assert(s_push_count == 1U);

    send_pointer(screen, LV_EVENT_PRESSED, 180, 5);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 220);
    assert(lv_lib_sheet_is_dragging(sheet));
    assert(lv_obj_get_y(sheet) == 0);
    assert(lv_obj_get_scroll_y(sheet) == 185);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 220);
    assert(lv_lib_sheet_is_open(sheet));
    assert(lv_lib_sheet_is_dragging(sheet));
    assert(fake_lvgl_all_animations_have_duration(
        LV_LIB_SHEET_ANIM_MS));
    fake_lvgl_finish_animations();
    assert(lv_obj_get_y(sheet) == 0);
    assert(lv_obj_get_scroll_y(sheet) == 0);
    assert(!lv_lib_sheet_is_dragging(sheet));

    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 220, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 220, 200);
    assert(s_wallpaper_moves == 1U);

    lv_lib_sheet_set_open(sheet, false, false);
    send_pointer(s_panel_control, LV_EVENT_PRESSED, 180, 10);
    send_pointer(s_panel_control, LV_EVENT_PRESSING, 180, 240);
    send_pointer(s_panel_control, LV_EVENT_RELEASED, 180, 240);
    assert(!lv_lib_sheet_is_dragging(sheet));
    assert(lv_obj_get_y(sheet) == 0);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    assert(s_wallpaper_moves == 1U);
    assert(s_push_count == 1U);

    s_modal_visible = true;
    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 200, 200);
    s_modal_visible = false;
    s_wallpaper_locked = true;
    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 200, 200);
    s_wallpaper_locked = false;
    s_transition_active = true;
    send_pointer(screen, LV_EVENT_PRESSED, 180, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 200, 200);
    assert(s_wallpaper_moves == 1U);

    s_transition_active = false;
    send_pointer(screen, LV_EVENT_PRESSED, 180, 5);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 100);
    send_pointer(screen, LV_EVENT_CANCEL, 180, 100);
    fake_lvgl_finish_animations();
    assert(!lv_lib_sheet_is_open(sheet));
    assert(lv_obj_get_y(sheet) == 0);
    assert(lv_obj_get_scroll_y(sheet) == 400);
    assert(fake_lvgl_scroll_to_y_count() > 0U);
    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 378);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 378);
    assert(s_push_count == 2U);

    ui_page_home.destroy();
    lv_obj_delete(screen);
}

static lv_obj_t *launcher_button(lv_obj_t *surface)
{
    lv_obj_t *content = fake_lvgl_child_at(surface, 0U);
    assert(content != NULL);
    lv_obj_t *button = fake_lvgl_child_at(content, 0U);
    assert(button != NULL);
    return button;
}

static void test_launcher_uses_same_press_owner_release_arena(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_navigation_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *surface = fake_lvgl_child_at(screen, 0U);
    assert(surface != NULL);
    assert(fake_lvgl_width(surface) == 358);
    assert(fake_lvgl_height(surface) == 358);
    assert(fake_lvgl_find_descendant_by_text(surface, "One") != NULL);

    lv_obj_t *button = launcher_button(surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(surface, "Two") != NULL);
    assert(fake_lvgl_wait_release_count() == 1U);

    button = launcher_button(surface);
    s_pop_result = ESP_ERR_INVALID_STATE;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 1U);
    assert(s_root_count == 0U);
    assert(s_last_transition == LV_LIB_PM_TRANSITION_DOWN);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_push_count == 0U);

    button = launcher_button(surface);
    s_pop_result = ESP_ERR_NOT_FOUND;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 2U);
    assert(s_root_count == 1U);
    assert(strcmp(s_last_page, "wallpaper") == 0);
    assert(s_last_transition == LV_LIB_PM_TRANSITION_DOWN);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 2U);
    assert(s_root_count == 1U);

    button = launcher_button(surface);
    s_transition_active = true;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(surface, "Two") != NULL);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);

    s_transition_active = false;
    button = launcher_button(surface);
    const uint32_t wait_before_upward =
        fake_lvgl_wait_release_count();
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 188);
    send_pointer(button, LV_EVENT_RELEASED, 180, 188);
    assert(fake_lvgl_wait_release_count() == wait_before_upward + 1U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);

    s_app_count = 1U;
    const uint32_t wait_before_single_app =
        fake_lvgl_wait_release_count();
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_wait_release_count() ==
           wait_before_single_app + 1U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);
    s_app_count = sizeof(s_apps) / sizeof(s_apps[0]);

    button = launcher_button(surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_RELEASED, 180, 200);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "app-two") == 0);
    assert(s_last_transition == LV_LIB_PM_TRANSITION_LEFT);

    ui_page_launcher.destroy();
    lv_obj_delete(screen);
}

static lv_obj_t *find_home_sheet(lv_obj_t *screen)
{
    for (size_t index = 0U;
         index < fake_lvgl_child_count(screen); ++index) {
        lv_obj_t *child = fake_lvgl_child_at(screen, index);
        if (fake_lvgl_height(child) == 400) {
            return child;
        }
    }
    return NULL;
}

static void test_home_wallpaper_failure_degrades_without_bricking_shell(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_navigation_fakes();
    s_wallpaper_build_result = false;

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_home.build(screen);
    assert(fake_lvgl_find_descendant_by_text(
               screen, "Wallpaper unavailable") != NULL);

    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 378);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 378);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "launcher") == 0);

    lv_obj_t *sheet = find_home_sheet(screen);
    assert(sheet != NULL);
    send_pointer(screen, LV_EVENT_PRESSED, 180, 5);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 220);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 220);
    assert(lv_lib_sheet_is_open(sheet));

    ui_page_home.destroy();
    lv_obj_delete(screen);
}

static void test_transition_distance_tracks_runtime_width(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(320, 360);
    ui_page_transition_sample_t sample = {0};
    assert(ui_page_transition_sample(
        UI_PAGE_TRANSITION_LEFT,
        ui_page_transition_duration_ms(), &sample));
    assert(sample.outgoing_x == -320);
    assert(sample.incoming_x == 0);
    assert(ui_page_transition_sample(
        UI_PAGE_TRANSITION_RIGHT, 0U, &sample));
    assert(sample.outgoing_x == 0);
    assert(sample.incoming_x == -320);
}

int main(void)
{
    test_sheet_notifies_settled_only_after_release_animation();
    test_sheet_membership_and_home_arena();
    test_launcher_uses_same_press_owner_release_arena();
    test_home_wallpaper_failure_degrades_without_bricking_shell();
    test_transition_distance_tracks_runtime_width();
    puts("EEBADGE_HOME_NAVIGATION_OK display=360x400 lock=12px owner=single");
    return 0;
}
