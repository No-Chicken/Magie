#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct lv_obj_t {
    uint32_t id;
    bool deleted;
} lv_obj_t;

typedef struct lv_timer_t lv_timer_t;
typedef void (*lv_timer_cb_t)(lv_timer_t *timer);

typedef enum {
    LV_SCR_LOAD_ANIM_NONE = 0,
    LV_SCR_LOAD_ANIM_MOVE_LEFT,
    LV_SCR_LOAD_ANIM_MOVE_RIGHT,
} lv_screen_load_anim_t;

lv_obj_t *lv_obj_create(lv_obj_t *parent);
void lv_obj_delete(lv_obj_t *object);
lv_obj_t *lv_screen_active(void);
void lv_screen_load(lv_obj_t *screen);
void lv_screen_load_anim(lv_obj_t *screen, lv_screen_load_anim_t animation,
                         uint32_t time, uint32_t delay, bool auto_delete);
lv_timer_t *lv_timer_create(lv_timer_cb_t callback, uint32_t period,
                            void *user_data);
void lv_timer_set_repeat_count(lv_timer_t *timer, int32_t repeat_count);
void lv_timer_del(lv_timer_t *timer);

void fake_lvgl_reset(void);
void fake_lvgl_fire_timers(void);
uint32_t fake_lvgl_live_object_count(void);
uint32_t fake_lvgl_live_timer_count(void);
uint32_t fake_lvgl_timer_handler_calls(void);
