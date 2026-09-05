#include "ui_input.h"
#include "lv_lib_pm.h"
#include "ui_asset_picker.h"
#include "system/ui_page_charge.h"
#include <string.h>

void ui_input_key(ui_notify_id_t key)
{
    lv_display_trigger_activity(NULL);
    /* page manager 已切换所有者，但 LVGL 仍可能在绘制旧 screen。 */
    if (lv_display_get_screen_loading(NULL)) return;
    const char *page = lv_lib_pm_current();
    if (!page) return;
    if (!strcmp(page, "home")) {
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
