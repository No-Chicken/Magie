#include "ui_input.h"
#include "lv_lib_pm.h"
#include "ui_asset_picker.h"
#include "ui_apps_mobile_dialog.h"
#include "menu/views/ui_menu_views.h"
#include "svc_apps.h"
#include "system/ui_page_charge.h"
#include <string.h>

void ui_input_key(ui_notify_id_t key)
{
    lv_display_trigger_activity(NULL);
    if(ui_apps_mobile_dialog_active()) {
        if(key==UI_NOTIFY_KEY_SHORT)ui_apps_mobile_dialog_back();
        return;
    }
    if(ui_menu_apps_modal_active()) {
        if(key==UI_NOTIFY_KEY_SHORT)(void)ui_menu_apps_back();
        return;
    }
    /* page manager 已切换所有者，但 LVGL 仍可能在绘制旧 screen。 */
    if (lv_display_get_screen_loading(NULL)) return;
    const char *page = lv_lib_pm_current();
    if (!page) return;
    /* 游戏接管用户键时，短按和双击交给 Guest；长按仍可退出。 */
    if (!strcmp(page, "app")) {
        if (key == UI_NOTIFY_KEY_LONG) {
            if (lv_lib_pm_can_pop()) lv_lib_pm_pop();
            else lv_lib_pm_goto("apps");
            return;
        }
        if (svc_apps_user_key_owned()) return;
    }
    if (!strcmp(page, "home") || !strcmp(page, "apps") || !strcmp(page, "app_install")) {
        lv_lib_pm_notify(key, NULL);
    } else if (ui_asset_picker_active()) {
        if (key == UI_NOTIFY_KEY_SHORT) ui_asset_picker_close();
    } else if (key == UI_NOTIFY_KEY_SHORT) {
        if (!strcmp(page, "charge")) ui_page_charge_back(LV_LIB_PM_DIR_AUTO);
        else if (lv_lib_pm_can_pop()) lv_lib_pm_pop();
    } else if (key == UI_NOTIFY_KEY_DOUBLE && !strcmp(page, "gif")) {
        lv_lib_pm_notify(key, NULL);
    }
}
