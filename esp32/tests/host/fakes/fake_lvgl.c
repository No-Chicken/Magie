#include "lvgl.h"

#include <stddef.h>
#include <stdlib.h>

struct lv_timer_t {
    lv_timer_cb_t callback;
    bool deleted;
};

#define FAKE_LVGL_MAX_OBJECTS 32U
#define FAKE_LVGL_MAX_TIMERS 16U

static lv_obj_t *s_objects[FAKE_LVGL_MAX_OBJECTS];
static lv_timer_t *s_timers[FAKE_LVGL_MAX_TIMERS];
static uint32_t s_next_object_id;
static lv_obj_t *s_active_screen;
static lv_obj_t *s_auto_delete_screen;
static uint32_t s_timer_handler_calls;

void fake_lvgl_reset(void)
{
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        free(s_objects[index]);
        s_objects[index] = NULL;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        free(s_timers[index]);
        s_timers[index] = NULL;
    }
    s_next_object_id = 0U;
    s_active_screen = NULL;
    s_auto_delete_screen = NULL;
    s_timer_handler_calls = 0U;
}

lv_obj_t *lv_obj_create(lv_obj_t *parent)
{
    (void)parent;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] == NULL) {
            s_objects[index] = calloc(1U, sizeof(*s_objects[index]));
            if (s_objects[index] != NULL) {
                s_objects[index]->id = ++s_next_object_id;
            }
            return s_objects[index];
        }
    }
    return NULL;
}

void lv_obj_delete(lv_obj_t *object)
{
    if (object != NULL) {
        object->deleted = true;
    }
}

lv_obj_t *lv_screen_active(void)
{
    return s_active_screen;
}

void lv_screen_load(lv_obj_t *screen)
{
    s_active_screen = screen;
}

void lv_screen_load_anim(lv_obj_t *screen, lv_screen_load_anim_t animation,
                         uint32_t time, uint32_t delay, bool auto_delete)
{
    (void)animation;
    (void)time;
    (void)delay;
    if (auto_delete) {
        s_auto_delete_screen = s_active_screen;
    }
    s_active_screen = screen;
}

lv_timer_t *lv_timer_create(lv_timer_cb_t callback, uint32_t period,
                            void *user_data)
{
    (void)period;
    (void)user_data;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] == NULL) {
            s_timers[index] = calloc(1U, sizeof(*s_timers[index]));
            if (s_timers[index] != NULL) {
                s_timers[index]->callback = callback;
            }
            return s_timers[index];
        }
    }
    return NULL;
}

void lv_timer_set_repeat_count(lv_timer_t *timer, int32_t repeat_count)
{
    (void)timer;
    (void)repeat_count;
}

void lv_timer_del(lv_timer_t *timer)
{
    if (timer != NULL) {
        timer->deleted = true;
    }
}

void fake_lvgl_fire_timers(void)
{
    if (s_auto_delete_screen != NULL) {
        lv_obj_delete(s_auto_delete_screen);
        s_auto_delete_screen = NULL;
    }
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        lv_timer_t *timer = s_timers[index];
        if (timer != NULL && !timer->deleted && timer->callback != NULL) {
            timer->callback(timer);
        }
        if (timer != NULL && timer->deleted) {
            free(timer);
            s_timers[index] = NULL;
        }
    }
}

uint32_t fake_lvgl_live_object_count(void)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_OBJECTS; ++index) {
        if (s_objects[index] != NULL && !s_objects[index]->deleted) {
            ++count;
        }
    }
    return count;
}

uint32_t fake_lvgl_live_timer_count(void)
{
    uint32_t count = 0U;
    for (size_t index = 0U; index < FAKE_LVGL_MAX_TIMERS; ++index) {
        if (s_timers[index] != NULL && !s_timers[index]->deleted) {
            ++count;
        }
    }
    return count;
}

uint32_t fake_lvgl_timer_handler_calls(void)
{
    return s_timer_handler_calls;
}
