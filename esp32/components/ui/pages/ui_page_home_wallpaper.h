#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

bool ui_page_home_wallpaper_build(lv_obj_t *screen);
void ui_page_home_wallpaper_destroy(void);
void ui_page_home_wallpaper_state(const app_ui_msg_t *message);
bool ui_page_home_wallpaper_move(int8_t direction);
bool ui_page_home_wallpaper_input_locked(void);
void ui_page_home_wallpaper_set_obscured(bool obscured);
void ui_page_home_wallpaper_set_rebind_visible(bool visible);
void ui_page_home_wallpaper_will_leave(void);
void ui_page_home_wallpaper_did_hide(void);
void ui_page_home_wallpaper_did_enter(void);

#ifdef __cplusplus
}
#endif
