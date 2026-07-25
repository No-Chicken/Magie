#pragma once

#include <stdbool.h>

#include "app_events.h"
#include "gesture_router.h"
#include "lvgl.h"

typedef struct {
    void (*gesture)(ui_gesture_t direction, void *context);
    void (*refresh)(void *context);
    void (*close)(void *context);
    void *context;
} codex_usage_view_callbacks_t;

bool codex_usage_view_render_icon(lv_obj_t *parent);
bool codex_usage_view_render(
    lv_obj_t *parent, const app_ui_codex_usage_state_t *state,
    const codex_usage_view_callbacks_t *callbacks);
