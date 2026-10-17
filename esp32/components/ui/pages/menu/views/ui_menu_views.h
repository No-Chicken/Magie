#pragma once
#include "../ui_menu_host.h"
#if CONFIG_TINYRT_TEST_CONSOLE
void ui_menu_transfer_test_cancel(void);
#endif
extern const ui_menu_view_t ui_menu_settings_view;
extern const ui_menu_view_t ui_menu_language_view;
extern const ui_menu_view_t ui_menu_games_view;
extern const ui_menu_view_t ui_menu_transfer_view;
void ui_menu_apps_focus(const char *app_id);

bool ui_menu_apps_modal_active(void);
bool ui_menu_apps_back(void);

extern const ui_menu_view_t ui_menu_images_view;
extern const ui_menu_view_t ui_menu_pairing_view;
