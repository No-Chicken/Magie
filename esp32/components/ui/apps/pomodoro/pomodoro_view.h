#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "lvgl.h"

typedef struct {
    void (*toggle)(void *context);
    void (*reset)(void *context);
    void (*settings)(bool open, void *context);
    void (*duration)(uint8_t phase, uint32_t seconds, void *context);
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} pomodoro_view_callbacks_t;

bool pomodoro_view_render_icon(lv_obj_t *parent);
bool pomodoro_view_render(lv_obj_t *parent,
                          const app_ui_pomodoro_state_t *state,
                          bool settings_open,
                          const pomodoro_view_callbacks_t *callbacks);
void pomodoro_view_set_hold_progress(bool active, uint8_t percent);
void pomodoro_view_stop(void);
