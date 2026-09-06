#include <assert.h>
#include <stdio.h>

#include "lv_lib_pm.h"
#include "lvgl.h"

static lv_obj_t *s_screen;
static lv_obj_t *s_label;
static lv_timer_t *s_timer;
static unsigned s_builds;
static unsigned s_destroys;
static unsigned s_ticks;

static void tick(lv_timer_t *timer)
{
    assert(timer == s_timer);
    assert(lv_obj_is_valid(s_screen));
    assert(lv_obj_is_valid(s_label));
    lv_label_set_text(s_label, "alive");
    ++s_ticks;
}

static void build(lv_obj_t *screen)
{
    /* A new page must never overlap the previous page's widget/timer owner. */
    assert(screen != NULL);
    assert(s_screen == NULL && s_label == NULL && s_timer == NULL);
    s_screen = screen;
    s_label = lv_label_create(screen);
    s_timer = lv_timer_create(tick, 50U, NULL);
    assert(s_label != NULL && s_timer != NULL);
    ++s_builds;
}

static void destroy(void)
{
    /* Main destroys page-owned state before LVGL frees the outgoing screen. */
    assert(lv_obj_is_valid(s_screen));
    assert(lv_obj_is_valid(s_label));
    assert(s_timer != NULL);
    lv_timer_del(s_timer);
    s_screen = NULL;
    s_label = NULL;
    s_timer = NULL;
    ++s_destroys;
}

int main(void)
{
    const lv_lib_pm_page_t pages[] = {
        {.name = "timer-owner-a", .build = build, .destroy = destroy},
        {.name = "timer-owner-b", .build = build, .destroy = destroy},
    };
    fake_lvgl_reset();
    lv_lib_pm_init();
    assert(lv_lib_pm_register(&pages[0]) == ESP_OK);
    assert(lv_lib_pm_register(&pages[1]) == ESP_OK);
    assert(lv_lib_pm_goto(pages[0].name) == ESP_OK);
    assert(s_builds == 1U && s_destroys == 0U);
    assert(fake_lvgl_last_screen_load_anim() == LV_SCR_LOAD_ANIM_NONE);
    fake_lvgl_fire_timers_before_screen_transition();
    assert(s_ticks == 1U);

    lv_obj_t *first_screen = s_screen;
    assert(lv_lib_pm_push(pages[1].name) == ESP_OK);
    assert(s_builds == 2U && s_destroys == 1U);
    assert(fake_lvgl_last_screen_load_anim() == LV_SCR_LOAD_ANIM_MOVE_LEFT);
    assert(lv_obj_is_valid(first_screen));
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers_before_screen_transition();
    assert(s_ticks == 2U);
    fake_lvgl_complete_screen_transition();
    assert(!lv_obj_is_valid(first_screen));

    /* Interrupt B -> A with A -> B: no delayed destroy may clear new state. */
    lv_lib_pm_pop();
    assert(s_builds == 3U && s_destroys == 2U);
    assert(fake_lvgl_last_screen_load_anim() == LV_SCR_LOAD_ANIM_MOVE_RIGHT);
    assert(lv_lib_pm_goto(pages[1].name) == ESP_OK);
    assert(s_builds == 4U && s_destroys == 3U);
    fake_lvgl_fire_timers();
    assert(s_ticks == 3U);
    assert(lv_screen_active() == s_screen);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_timer_create_count() == 4U);
    assert(fake_lvgl_timer_delete_count() == 3U);
    assert(fake_lvgl_timer_double_delete_count() == 0U);
    assert(fake_lvgl_timer_handler_calls() == 0U);
    destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    puts("EEBADGE_LVGL_TIMER_OWNERSHIP_OK ui_handler_calls=0 builds=4 destroys=4 interrupted_transition=safe");
    return 0;
}
