#pragma once
#include "ui_helpers.h"
#include "eebadge/events/app_event_ids.h"
typedef enum {
    UI_MENU_HOME, UI_MENU_SETTINGS, UI_MENU_GAMES, UI_MENU_WEATHER,
    UI_MENU_TRANSFER, UI_MENU_POMODORO, UI_MENU_CODEX_USAGE, UI_MENU_COUNT
} ui_menu_id_t;
typedef struct {
    const char *icon;
    lv_i18n_key_t title;
    app_id_t subapp_icon;
} ui_menu_item_t;
extern const ui_menu_item_t ui_menu_items[UI_MENU_COUNT];
