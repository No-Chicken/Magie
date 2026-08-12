#include "ui_page_home.h"

#include "lv_lib_sheet.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "ui_page_home_panel.h"
#include "ui_page_home_wallpaper.h"

#define SCREEN_W 466

static lv_obj_t *s_sheet;
static lv_obj_t *s_panel;

static void sheet_state_cb(
    lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    (void)sheet;
    ui_page_home_wallpaper_set_obscured(
        state != LV_LIB_SHEET_SETTLED_CLOSED);
}

static void gesture_cb(lv_event_t *event)
{
    (void)event;
    if (lv_lib_sheet_is_dragging(s_sheet) ||
        lv_lib_sheet_is_open(s_sheet)) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    const lv_dir_t direction = lv_indev_get_gesture_dir(indev);
    if (direction == LV_DIR_LEFT) {
        (void)ui_page_home_wallpaper_move(1);
    } else if (direction == LV_DIR_RIGHT) {
        (void)ui_page_home_wallpaper_move(-1);
    }
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    (void)ui_page_home_wallpaper_build(screen);
    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    s_sheet = lv_lib_sheet_create(screen, SCREEN_W);
    if (s_sheet != NULL) {
        lv_lib_sheet_set_state_cb(s_sheet, sheet_state_cb);
        s_panel = ui_page_home_panel_create(
            lv_lib_sheet_get_content(s_sheet));
    }
}

static void destroy(void)
{
    ui_page_home_wallpaper_will_leave();
    ui_page_home_wallpaper_destroy();
    s_sheet = NULL;
    s_panel = NULL;
    ui_page_home_panel_reset();
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(lv_screen_active());
    }
}

void ui_page_home_state(const app_ui_msg_t *message)
{
    ui_page_home_wallpaper_state(message);
}

const lv_lib_pm_page_t ui_page_home = {
    .name = "home",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
