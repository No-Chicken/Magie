#pragma once
#include <stdbool.h>
/* Call only from the LVGL owner task. The service owns deadlines and writes. */
void ui_apps_mobile_dialog_poll(void);
bool ui_apps_mobile_dialog_active(void);
void ui_apps_mobile_dialog_back(void);
