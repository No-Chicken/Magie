#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_animation.h"
#include "page_transition.h"
#include "ui_page_launcher.h"

const lv_font_t eepaki_font_22 = {.line_height = 22U};

static uint32_t s_push_count;
static uint32_t s_pop_count;
static uint32_t s_root_count;
static const char *s_last_page;
static lv_lib_pm_transition_t s_last_transition;
static esp_err_t s_pop_result;
static bool s_transition_active;
static size_t s_app_count;

static const lv_lib_pm_page_t s_page_one = {.name = "app-one"};
static const lv_lib_pm_page_t s_page_two = {.name = "app-two"};

static bool render_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

static const ui_app_descriptor_t s_apps[] = {
    {
        .app_id = APP_ID_WEATHER,
        .display_name = "One",
        .page = &s_page_one,
        .render_launcher_icon = render_icon,
    },
    {
        .app_id = APP_ID_POMODORO,
        .display_name = "Two",
        .page = &s_page_two,
        .render_launcher_icon = render_icon,
    },
};

size_t app_registry_count(void)
{
    return s_app_count;
}

const ui_app_descriptor_t *app_registry_at(size_t index)
{
    return index < app_registry_count() ? &s_apps[index] : NULL;
}

void lv_lib_anim_fade_in(lv_obj_t *object, uint32_t duration_ms)
{
    assert(object != NULL);
    assert(duration_ms == 160U);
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
    return ESP_OK;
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
    return ESP_OK;
}

static void send_pointer(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static lv_obj_t *launcher_button(lv_obj_t *surface)
{
    lv_obj_t *content = fake_lvgl_child_at(surface, 0U);
    assert(content != NULL);
    lv_obj_t *button = fake_lvgl_child_at(content, 0U);
    assert(button != NULL);
    return button;
}

static void reset_fakes(void)
{
    s_push_count = 0U;
    s_pop_count = 0U;
    s_root_count = 0U;
    s_last_page = NULL;
    s_last_transition = LV_LIB_PM_TRANSITION_NONE;
    s_pop_result = ESP_OK;
    s_transition_active = false;
    s_app_count = sizeof(s_apps) / sizeof(s_apps[0]);
}

static void test_launcher_is_terminal_root_and_selection_survives_app(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();
    lv_obj_t *first_screen = lv_obj_create(NULL);
    ui_page_launcher.build(first_screen);
    lv_obj_t *first_surface = fake_lvgl_child_at(first_screen, 0U);
    lv_obj_t *button = launcher_button(first_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(first_surface, "Two") != NULL);
    button = launcher_button(first_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_RELEASED, 180, 200);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "app-two") == 0);
    ui_page_launcher.destroy();

    lv_obj_t *second_screen = lv_obj_create(NULL);
    ui_page_launcher.build(second_screen);
    lv_obj_t *second_surface = fake_lvgl_child_at(second_screen, 0U);
    assert(fake_lvgl_find_descendant_by_text(second_surface, "Two") != NULL);
    button = launcher_button(second_surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);

    ui_page_launcher.destroy();
    lv_obj_delete(second_screen);
    lv_obj_delete(first_screen);
}

static void test_launcher_carousel_and_open(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *surface = fake_lvgl_child_at(screen, 0U);
    assert(surface != NULL);
    assert(fake_lvgl_find_descendant_by_text(surface, "One") != NULL);

    lv_obj_t *button = launcher_button(surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(surface, "Two") != NULL);
    assert(fake_lvgl_wait_release_count() == 1U);
    assert(s_push_count == 0U);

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

static void test_invalid_state_does_not_fallback(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *button = launcher_button(fake_lvgl_child_at(screen, 0U));

    s_pop_result = ESP_ERR_INVALID_STATE;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);

    ui_page_launcher.destroy();
    lv_obj_delete(screen);
}

static void test_transition_active_blocks_navigation(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *button = launcher_button(fake_lvgl_child_at(screen, 0U));

    s_transition_active = true;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);
    assert(s_push_count == 0U);

    ui_page_launcher.destroy();
    lv_obj_delete(screen);
}

static void test_single_app_swipe_is_stable(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();
    s_app_count = 1U;

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *surface = fake_lvgl_child_at(screen, 0U);
    assert(fake_lvgl_find_descendant_by_text(surface, "One") != NULL);
    lv_obj_t *button = launcher_button(surface);

    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 168, 200);
    send_pointer(button, LV_EVENT_RELEASED, 168, 200);
    assert(fake_lvgl_find_descendant_by_text(surface, "One") != NULL);
    assert(fake_lvgl_wait_release_count() == 1U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);

    button = launcher_button(surface);
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_RELEASED, 180, 200);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 1U);
    assert(strcmp(s_last_page, "app-one") == 0);

    ui_page_launcher.destroy();
    lv_obj_delete(screen);
}

static void test_reverse_vertical_gesture_consumes_click(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *button = launcher_button(fake_lvgl_child_at(screen, 0U));

    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 188);
    send_pointer(button, LV_EVENT_RELEASED, 180, 188);
    assert(fake_lvgl_wait_release_count() == 1U);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);
    assert(lv_obj_send_event(button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_push_count == 0U);

    ui_page_launcher.destroy();
    lv_obj_delete(screen);
}

static void test_duplicate_release_navigates_once(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_fakes();

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_launcher.build(screen);
    lv_obj_t *button = launcher_button(fake_lvgl_child_at(screen, 0U));

    s_pop_result = ESP_ERR_NOT_FOUND;
    send_pointer(button, LV_EVENT_PRESSED, 180, 200);
    send_pointer(button, LV_EVENT_PRESSING, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    send_pointer(button, LV_EVENT_RELEASED, 180, 212);
    assert(s_pop_count == 0U);
    assert(s_root_count == 0U);

    ui_page_launcher.destroy();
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
}

static void test_right_transition_tracks_runtime_width(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(320, 360);
    ui_page_transition_sample_t sample = {0};
    assert(ui_page_transition_sample(
        UI_PAGE_TRANSITION_RIGHT, 0U, &sample));
    assert(sample.outgoing_x == 0);
    assert(sample.incoming_x == -320);
    assert(ui_page_transition_sample(
        UI_PAGE_TRANSITION_RIGHT,
        ui_page_transition_duration_ms(), &sample));
    assert(sample.outgoing_x == 320);
    assert(sample.incoming_x == 0);
}

int main(void)
{
    test_launcher_carousel_and_open();
    test_invalid_state_does_not_fallback();
    test_transition_active_blocks_navigation();
    test_single_app_swipe_is_stable();
    test_reverse_vertical_gesture_consumes_click();
    test_duplicate_release_navigates_once();
    test_launcher_is_terminal_root_and_selection_survives_app();
    test_transition_distance_tracks_runtime_width();
    test_right_transition_tracks_runtime_width();
    puts("EEBADGE_HOME_NAVIGATION_OK root=launcher "
         "fallback=not-found-only transition=fenced single=stable "
         "vertical=consumed release=once geometry=runtime");
    return 0;
}
