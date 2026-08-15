#pragma once

#include <stdbool.h>

#include "lv_lib_pm.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_lib_pm_page_t wallpaper_root_page;
void wallpaper_root_will_leave(void);
void wallpaper_root_did_hide(void);
void wallpaper_root_did_enter(void);
void wallpaper_root_set_rebind_visible(bool visible);
void wallpaper_root_set_settings_obscured(bool obscured);
void wallpaper_root_state_applied(void);

#ifdef __cplusplus
}
#endif
