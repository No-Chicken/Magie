#include "ui_menu_model.h"
#include "ui_icons.h"
const ui_menu_item_t ui_menu_items[UI_MENU_COUNT] = {
    [UI_MENU_HOME] = {UI_ICON_GALLERY, LV_I18N_MENU_HOME},
    [UI_MENU_SETTINGS] = {UI_ICON_SETTINGS, LV_I18N_SETTINGS},
    [UI_MENU_GAMES] = {UI_ICON_GAMES, LV_I18N_MENU_GAMES},
    [UI_MENU_TRANSFER] = {UI_ICON_BLUETOOTH, LV_I18N_MENU_TRANSFER},
};
