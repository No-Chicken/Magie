#pragma once

#include <stdbool.h>

#include "app_events.h"
#include "gesture_router.h"
#include "lvgl.h"

typedef struct {
    void (*gesture)(ui_gesture_t direction, void *context);
    void (*close)(void *context);
    void *context;
} weather_view_callbacks_t;

bool weather_view_render_icon(lv_obj_t *parent);
bool weather_view_render(lv_obj_t *parent,
                         const app_ui_weather_state_t *state,
                         const weather_view_callbacks_t *callbacks);
void weather_view_stop(void);
