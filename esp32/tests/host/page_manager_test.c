#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "app_registry.h"
#include "lv_lib_pm.h"
#include "lvgl.h"
#include "ui_page_lifecycle.h"

static int s_events[96];
static size_t s_event_count;
static uint32_t s_a_states;
static uint32_t s_b_states;
static uint32_t s_a_builds;
static uint32_t s_a_enters;
static uint32_t s_a_leaves;
static uint32_t s_a_destroys;
static uint32_t s_b_builds;
static uint32_t s_b_enters;
static uint32_t s_b_leaves;
static uint32_t s_b_destroys;
static uint32_t s_home_builds;
static uint32_t s_home_enters;
static uint32_t s_home_leaves;
static uint32_t s_home_destroys;
static uint32_t s_home_hidden;
static lv_obj_t *s_home_screen;

static void record(int event)
{
    assert(s_event_count < sizeof(s_events) / sizeof(s_events[0]));
    s_events[s_event_count++] = event;
}

static void build_a(lv_obj_t *screen)
{
    assert(screen != NULL);
    ++s_a_builds;
    record(1);
}
static void enter_a(void) { ++s_a_enters; record(2); }
static void leave_a(void) { ++s_a_leaves; record(4); }
static void destroy_a(void) { ++s_a_destroys; record(7); }
static void build_b(lv_obj_t *screen)
{
    assert(screen != NULL);
    ++s_b_builds;
    record(3);
}
static void enter_b(void) { ++s_b_enters; record(6); }
static void leave_b(void) { ++s_b_leaves; record(8); }
static void destroy_b(void) { ++s_b_destroys; record(11); }

static void home_did_hide(void)
{
    ++s_home_hidden;
}

static void build_home(lv_obj_t *screen)
{
    assert(screen != NULL);
    ++s_home_builds;
    s_home_screen = screen;
    record(20);
}
static void destroy_home(void) { ++s_home_destroys; record(23); }
static void enter_home(void) { ++s_home_enters; record(21); }
static void leave_home(void) { ++s_home_leaves; record(22); }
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
    .name = "wallpaper",
    .build = build_home,
    .destroy = destroy_home,
};

static const ui_page_lifecycle_resident_t s_home_lifecycle = {
    .page_name = "wallpaper",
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

static void reset_lifecycle_counters(void)
{
    s_a_builds = 0U;
    s_a_enters = 0U;
    s_a_leaves = 0U;
    s_a_destroys = 0U;
    s_b_builds = 0U;
    s_b_enters = 0U;
    s_b_leaves = 0U;
    s_b_destroys = 0U;
    s_home_builds = 0U;
    s_home_enters = 0U;
    s_home_leaves = 0U;
    s_home_destroys = 0U;
    s_home_hidden = 0U;
    s_home_screen = NULL;
}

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
    ui_page_lifecycle_install(NULL);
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
    reset_lifecycle_counters();
    lv_lib_pm_init();
    app_registry_init();
    assert(lv_lib_pm_register(&s_page_home) == ESP_OK);
    assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
    assert(lv_lib_pm_set_resident_root(
               "missing", home_did_hide) == ESP_ERR_NOT_FOUND);
    assert(lv_lib_pm_set_resident_root(
               "wallpaper", home_did_hide) == ESP_OK);
    assert(app_registry_register(&s_app_a) == ESP_OK);
    ui_page_lifecycle_install(&s_home_lifecycle);

    assert(lv_lib_pm_goto("wallpaper") == ESP_OK);
    lv_obj_t *const resident_home_screen = s_home_screen;
    assert(resident_home_screen != NULL);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(s_event_count == 2U);
    assert(s_events[0] == 20 && s_events[1] == 21);
    assert(lv_lib_pm_goto("a") == ESP_OK);
    assert(s_event_count == 5U);
    assert(s_events[2] == 1);
    assert(s_events[3] == 22);
    assert(s_events[4] == 2);
    /* The PM completion timer and LVGL animation share a timer list. If the
     * PM timer runs first, retained Home resources must keep the transition
     * fence active until SCREEN_UNLOADED completes their handoff. */
    fake_lvgl_fire_timers_before_screen_transition();
    assert(s_home_hidden == 0U);
    assert(lv_lib_pm_transition_active());
    fake_lvgl_complete_screen_transition();
    assert(!lv_lib_pm_transition_active());
    assert(s_event_count == 5U);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(s_home_hidden == 1U);
    assert(fake_lvgl_live_object_count() == 2U);

    assert(lv_lib_pm_goto("wallpaper") == ESP_OK);
    assert(s_event_count == 7U);
    assert(s_events[5] == 4);
    assert(s_events[6] == 21);
    assert(lv_display_get_screen_loading(NULL) == resident_home_screen);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    fake_lvgl_fire_timers();
    assert(s_event_count == 8U && s_events[7] == 7);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(lv_screen_active() == resident_home_screen);
    assert(fake_lvgl_live_object_count() == 1U);

    /* Directional root/stack flow: wallpaper -> launcher/app -> wallpaper. */
    fake_lvgl_reset();
    s_event_count = 0U;
    reset_lifecycle_counters();
    lv_lib_pm_init();
    app_registry_init();
    assert(lv_lib_pm_register(&s_page_home) == ESP_OK);
    assert(lv_lib_pm_register(&s_page_a) == ESP_OK);
    assert(lv_lib_pm_register(&s_page_b) == ESP_OK);
    assert(lv_lib_pm_set_resident_root(
               "wallpaper", home_did_hide) == ESP_OK);
    assert(app_registry_register(&s_app_a) == ESP_OK);
    assert(app_registry_register(&s_app_b) == ESP_OK);
    ui_page_lifecycle_install(NULL);
    ui_page_lifecycle_install(&s_home_lifecycle);

    assert(lv_lib_pm_goto_root_ex(
               "wallpaper", LV_LIB_PM_TRANSITION_NONE) == ESP_OK);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    const size_t root_events = s_event_count;
    assert(lv_lib_pm_push_ex(
               "wallpaper", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(s_event_count == root_events);
    assert(!lv_lib_pm_can_pop());

    /* Transition bookkeeping must exist before a navigation is accepted. */
    fake_lvgl_fail_next_timer_create();
    const size_t before_timer_failure = s_event_count;
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_ERR_NO_MEM);
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(!lv_lib_pm_can_pop());
    assert(!lv_lib_pm_transition_active());
    assert(s_event_count == before_timer_failure);
    assert(s_a_builds == 0U && s_a_enters == 0U &&
           s_a_leaves == 0U && s_a_destroys == 0U);
    assert(s_home_leaves == 0U && s_home_destroys == 0U);

    /* Before LVGL's first animation tick, active is still Home and A is the
     * loading screen. A rapid pop must reverse to the retained Home instead
     * of being ignored by LVGL's active==target early return. */
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(lv_screen_active() == s_home_screen);
    assert(lv_display_get_screen_loading(NULL) != NULL);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(lv_display_get_screen_loading(NULL) == s_home_screen);
    fake_lvgl_fire_timers();
    assert(lv_screen_active() == s_home_screen);
    assert(lv_display_get_screen_loading(NULL) == NULL);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(s_home_hidden == 0U);
    assert(s_a_builds == 1U && s_a_enters == 1U &&
           s_a_leaves == 1U && s_a_destroys == 1U);
    assert(!lv_lib_pm_can_pop());

    /* A rapid Home -> A -> B can supersede Home's LVGL unload event. The PM
     * completion fence still settles retained resources exactly once. */
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(lv_lib_pm_push_ex(
               "b", LV_LIB_PM_TRANSITION_LEFT) == ESP_OK);
    assert(s_home_hidden == 1U);
    fake_lvgl_fire_timers();
    assert(s_home_hidden == 1U);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(s_a_destroys == 2U);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(s_home_hidden == 1U);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    const uint32_t hidden_before_direct = s_home_hidden;
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(lv_lib_pm_goto_direct("b") == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "b") == 0);
    assert(lv_obj_is_valid(s_home_screen));
    assert(s_home_hidden == hidden_before_direct + 1U);
    fake_lvgl_fire_timers();
    assert(s_home_hidden == hidden_before_direct + 1U);
    assert(lv_obj_is_valid(s_home_screen));
    assert(s_home_destroys == 0U);
    assert(lv_lib_pm_goto_root_ex(
               "wallpaper", LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(s_home_builds == 1U && s_home_destroys == 0U);
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(lv_lib_pm_push_ex(
               "b", LV_LIB_PM_TRANSITION_NONE) == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "b") == 0);
    assert(lv_obj_is_valid(s_home_screen));
    assert(lv_lib_pm_goto_root_ex(
               "wallpaper", LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(s_home_builds == 1U && s_home_destroys == 0U);

    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(fake_lvgl_last_screen_load_anim() ==
           LV_SCR_LOAD_ANIM_MOVE_TOP);
    assert(lv_lib_pm_push_ex(
               "b", LV_LIB_PM_TRANSITION_LEFT) == ESP_OK);
    assert(fake_lvgl_last_screen_load_anim() ==
           LV_SCR_LOAD_ANIM_MOVE_LEFT);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "a") == 0);
    assert(fake_lvgl_last_screen_load_anim() ==
           LV_SCR_LOAD_ANIM_MOVE_RIGHT);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(fake_lvgl_last_screen_load_anim() ==
           LV_SCR_LOAD_ANIM_MOVE_BOTTOM);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) ==
           ESP_ERR_NOT_FOUND);
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    fake_lvgl_fire_timers();
    assert(s_home_builds == 1U && s_home_destroys == 0U);

    /* Programmatic rapid A -> B -> A keeps exact observer/destroy ownership. */
    s_a_builds = 0U;
    s_a_enters = 0U;
    s_a_leaves = 0U;
    s_a_destroys = 0U;
    s_b_builds = 0U;
    s_b_enters = 0U;
    s_b_leaves = 0U;
    s_b_destroys = 0U;
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    assert(lv_lib_pm_push_ex(
               "b", LV_LIB_PM_TRANSITION_LEFT) == ESP_OK);
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(s_a_builds == 2U && s_a_enters == 2U);
    assert(s_a_leaves == 1U && s_a_destroys == 1U);
    assert(s_b_builds == 1U && s_b_enters == 1U);
    assert(s_b_leaves == 1U && s_b_destroys == 1U);
    assert(s_home_builds == 1U && s_home_destroys == 0U);

    /* Legacy next/prev clear a valid back stack only after a successful load. */
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(lv_lib_pm_push_ex(
               "a", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(lv_lib_pm_can_pop());
    fake_lvgl_fail_create_after(0U);
    lv_lib_pm_next();
    assert(strcmp(lv_lib_pm_current(), "a") == 0);
    assert(lv_lib_pm_can_pop());
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);

    assert(lv_lib_pm_push_ex(
               "b", LV_LIB_PM_TRANSITION_UP) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(lv_lib_pm_can_pop());
    fake_lvgl_fail_create_after(0U);
    lv_lib_pm_prev();
    assert(strcmp(lv_lib_pm_current(), "b") == 0);
    assert(lv_lib_pm_can_pop());
    assert(lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN) == ESP_OK);
    fake_lvgl_fire_timers();
    assert(strcmp(lv_lib_pm_current(), "wallpaper") == 0);
    assert(s_home_builds == 1U && s_home_destroys == 0U);

    puts("EEBADGE_PAGE_MANAGER_OK lifecycle=composite wallpaper=root transition=directional pending-destroy=flushed");
    return 0;
}
