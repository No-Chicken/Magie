#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "wallpaper_runtime.h"

_Static_assert(
    BSP_WALLPAPER_RGB565_BYTES == 434312U,
    "wallpaper PSRAM budget assumes canonical RGB565 size");

typedef void (*wallpaper_controller_modal_abort_cb_t)(void *context);

void wallpaper_controller_build(lv_obj_t *screen);
void wallpaper_controller_destroy(void);
void wallpaper_controller_enter(void);
void wallpaper_controller_leave(void);
bool wallpaper_controller_visit_active(void);
bool wallpaper_controller_prepare_modal_preemption(void);
void wallpaper_controller_set_modal_preemption_abort_callback(
    wallpaper_controller_modal_abort_cb_t callback, void *context);
void wallpaper_controller_state(const app_ui_msg_t *message);
void wallpaper_controller_set_settings_obscured(bool obscured);
bool wallpaper_controller_render_icon(lv_obj_t *parent);
