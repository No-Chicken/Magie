#pragma once
#include "lv_lib_pm.h"

/* Home page: title, a live counter (fed from the app_events queue) and a
   button to the settings page. */
extern const lv_lib_pm_page_t ui_page_main;

/* Update the counter label. Called from the UI lv_timer (LVGL context). */
void ui_page_main_set_counter(int32_t value);
