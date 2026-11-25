#pragma once
#include "lv_lib_pm.h"
extern const lv_lib_pm_page_t ui_page_apps;
extern const lv_lib_pm_page_t ui_page_apps_list;
extern const lv_lib_pm_page_t ui_page_app_install;
bool ui_page_apps_busy(void);
/* LVGL task/display lock only. Session is produced by svc, never relaunched here. */
void ui_page_apps_show_session(uint32_t session);
void ui_page_apps_poll(void);
void ui_page_apps_frame_ready(void);

void ui_page_apps_init_fonts(void);
