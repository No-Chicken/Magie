#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "lvgl.h"

typedef struct {
    void (*hold_begin)(void *context);
    void (*hold_release)(void *context);
    void (*hold_cancel)(void *context);
    void *context;
} weather_view_callbacks_t;

bool weather_view_render_icon(lv_obj_t *parent);
bool weather_view_render(lv_obj_t *parent,
                         const app_ui_weather_state_t *state,
                         const weather_view_callbacks_t *callbacks);
void weather_view_set_hold_progress(bool active, uint8_t percent);
void weather_view_stop(void);
