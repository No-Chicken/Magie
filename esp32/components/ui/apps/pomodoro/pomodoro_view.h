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

typedef struct {
    lv_obj_t *surface;
    lv_obj_t *main_arc;
    lv_obj_t *title;
    lv_obj_t *status;
    lv_obj_t *timer;
    lv_obj_t *timer_hit;
    lv_obj_t *ordinal;
    lv_obj_t *task;
    lv_obj_t *primary;
    lv_obj_t *primary_label;
    lv_obj_t *reset;
    lv_obj_t *reset_arc;
    lv_obj_t *reset_tip;
    lv_obj_t *hold_arc;
    lv_obj_t *dots[4];
    lv_obj_t *settings_overlay;
    lv_obj_t *settings_panel;
    lv_obj_t *rollers[4];
    lv_obj_t *settings_hint;
    lv_obj_t *cancel;
    lv_obj_t *confirm;
    pomodoro_view_callbacks_t callbacks;
    uint32_t configured_duration_seconds;
    int32_t main_arc_target;
    uint8_t active_phase;
    bool main_arc_target_initialized;
    bool settings_open;
} pomodoro_view_t;

bool pomodoro_view_render_icon(lv_obj_t *parent);
bool pomodoro_view_create(
    pomodoro_view_t *view,
    lv_obj_t *parent,
    const pomodoro_view_callbacks_t *callbacks);
void pomodoro_view_update(
    pomodoro_view_t *view,
    const app_ui_pomodoro_state_t *state);
void pomodoro_view_set_hold_progress(
    pomodoro_view_t *view, bool active, uint8_t percent);
void pomodoro_view_destroy(pomodoro_view_t *view);
