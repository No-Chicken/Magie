#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_pm.h"
#include "lvgl.h"
#include "ui_page_lifecycle.h"

static int s_events[32];
static size_t s_event_count;
static uint32_t s_a_states;
static uint32_t s_b_states;

static void record(int event)
{
    assert(s_event_count < sizeof(s_events) / sizeof(s_events[0]));
    s_events[s_event_count++] = event;
}

static void build_a(lv_obj_t *screen) { assert(screen != NULL); record(1); }
static void enter_a(void) { record(2); }
static void leave_a(void) { record(4); }
static void destroy_a(void) { record(7); }
static void build_b(lv_obj_t *screen) { assert(screen != NULL); record(3); }
static void enter_b(void) { record(6); }
static void leave_b(void) { record(8); }
static void destroy_b(void) { record(11); }
static void build_home(lv_obj_t *screen)
{
    assert(screen != NULL);
    record(20);
}
static void destroy_home(void) { record(23); }
static void enter_home(void) { record(21); }
static void leave_home(void) { record(22); }
static void notify_a(int id, const void *data)
{
    assert(id == 77);
    assert(data == &s_a_states);
    record(12);
}

static void state_a(const app_ui_msg_t *message)
{
    assert(message->app_id == APP_ID_WEATHER);
    ++s_a_states;
}

static void state_b(const app_ui_msg_t *message)
{
    assert(message->app_id == APP_ID_POMODORO);
    ++s_b_states;
}

static bool render_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

static const lv_lib_pm_page_t s_page_a = {
    .name = "a",
    .build = build_a,
    .destroy = destroy_a,
    .on_notify = notify_a,
};

static const lv_lib_pm_page_t s_page_b = {
    .name = "b",
    .build = build_b,
    .destroy = destroy_b,
};

static const lv_lib_pm_page_t s_page_home = {
    .name = "home",
    .build = build_home,
    .destroy = destroy_home,
};

static const ui_page_lifecycle_resident_t s_home_lifecycle = {
    .page_name = "home",
    .will_leave = leave_home,
    .did_enter = enter_home,
};

static const ui_app_descriptor_t s_app_a = {
    .app_id = APP_ID_WEATHER,
    .display_name = "A",
    .page = &s_page_a,
    .render_launcher_icon = render_icon,
    .on_state = state_a,
    .activate = enter_a,
    .deactivate = leave_a,
};

static const ui_app_descriptor_t s_app_b = {
    .app_id = APP_ID_POMODORO,
    .display_name = "B",
    .page = &s_page_b,
    .render_launcher_icon = render_icon,
    .on_state = state_b,
    .activate = enter_b,
    .deactivate = leave_b,
};

int main(void)
{
    fake_lvgl_reset();
    lv_lib_pm_init();
    app_registry_init();
    assert(lv_lib_pm_current() == NULL);
    assert(lv_lib_pm_goto("missing") == ESP_ERR_NOT_FOUND);
    assert(lv_lib_pm_goto_direct("missing") == ESP_ERR_NOT_FOUND);
    lv_lib_pm_next();
    lv_lib_pm_prev();
    assert(s_event_count == 0U);
    assert(fake_lvgl_live_object_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);

    assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
    assert(lv_lib_pm_register(&s_page_b) == ESP_OK);
    assert(app_registry_register(&s_app_a) == ESP_OK);
    assert(app_registry_register(&s_app_b) == ESP_OK);
    assert(app_registry_count() == 2U);
    assert(app_registry_at(0U) == &s_app_a);

    assert(lv_lib_pm_goto("a") == ESP_OK);
    assert(s_event_count == 2U);
    assert(s_events[0] == 1 && s_events[1] == 2);
    assert(fake_lvgl_live_object_count() == 1U);

    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    assert(app_registry_route_state(&message));
    assert(s_a_states == 1U);

    const size_t same_page_events = s_event_count;
    const uint32_t same_page_objects =
        fake_lvgl_live_object_count();
    const uint32_t same_page_timers =
        fake_lvgl_live_timer_count();
    assert(lv_lib_pm_goto("a") == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "a") == 0);
    assert(s_event_count == same_page_events);
    assert(fake_lvgl_live_object_count() == same_page_objects);
    assert(fake_lvgl_live_timer_count() == same_page_timers);
    assert(app_registry_route_state(&message));
    assert(s_a_states == 2U);

    assert(lv_lib_pm_goto_direct("a") == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "a") == 0);
    assert(s_event_count == same_page_events);
    assert(fake_lvgl_live_object_count() == same_page_objects);
    assert(fake_lvgl_live_timer_count() == same_page_timers);
    assert(app_registry_route_state(&message));
    assert(s_a_states == 3U);

    assert(lv_lib_pm_goto("b") == ESP_OK);
    assert(s_event_count == 5U);
    assert(s_events[2] == 3);
    assert(s_events[3] == 4);
    assert(s_events[4] == 6);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(lv_lib_pm_transition_active());
    assert(lv_lib_pm_goto("a") == ESP_OK);
    assert(s_event_count == 9U);
    assert(s_events[5] == 7);
    assert(s_events[6] == 1);
    assert(s_events[7] == 8);
    assert(s_events[8] == 2);
    assert(app_registry_route_state(&message));
    assert(s_a_states == 4U);

    message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    assert(!app_registry_route_state(&message));

    fake_lvgl_fire_timers();
    assert(s_event_count == 10U && s_events[9] == 11);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_live_object_count() == 1U);

    assert(lv_lib_pm_goto("b") == ESP_OK);
    assert(s_event_count == 13U);
    assert(s_events[10] == 3);
    assert(s_events[11] == 4);
    assert(s_events[12] == 6);
    fake_lvgl_fire_timers();
    assert(s_event_count == 14U && s_events[13] == 7);
    assert(fake_lvgl_live_object_count() == 1U);

    assert(lv_lib_pm_goto_direct("a") == ESP_OK);
    assert(s_event_count == 18U);
    assert(s_events[14] == 1);
    assert(s_events[15] == 8);
    assert(s_events[16] == 11);
    assert(s_events[17] == 2);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_live_object_count() == 1U);

    lv_lib_pm_notify(77, &s_a_states);
    assert(s_event_count == 19U && s_events[18] == 12);

    fake_lvgl_reset();
    s_event_count = 0U;
    lv_lib_pm_init();
    app_registry_init();
    assert(lv_lib_pm_register(&s_page_home) == ESP_OK);
    assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
    assert(app_registry_register(&s_app_a) == ESP_OK);
    ui_page_lifecycle_install(&s_home_lifecycle);

    assert(lv_lib_pm_goto("home") == ESP_OK);
    assert(s_event_count == 2U);
    assert(s_events[0] == 20 && s_events[1] == 21);
    assert(lv_lib_pm_goto("a") == ESP_OK);
    assert(s_event_count == 5U);
    assert(s_events[2] == 1);
    assert(s_events[3] == 22);
    assert(s_events[4] == 2);
    fake_lvgl_fire_timers();
    assert(s_event_count == 6U && s_events[5] == 23);

    assert(lv_lib_pm_goto("home") == ESP_OK);
    assert(s_event_count == 9U);
    assert(s_events[6] == 20);
    assert(s_events[7] == 4);
    assert(s_events[8] == 21);
    fake_lvgl_fire_timers();
    assert(s_event_count == 10U && s_events[9] == 7);

    puts("EEBADGE_PAGE_MANAGER_OK lifecycle=composite home=resident transition=pending-destroy");
    return 0;
}
