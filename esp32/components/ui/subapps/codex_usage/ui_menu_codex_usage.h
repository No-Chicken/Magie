#pragma once
#include "pages/menu/ui_menu_host.h"
#include "eebadge/events/ui_state.h"

/* Private implementation contract; hosts use subapps/ui_subapps.h. */
extern const ui_menu_view_t ui_menu_codex_usage_view;
void ui_menu_codex_usage_state(const app_ui_msg_t *message);
