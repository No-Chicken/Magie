#include "ui_page_settings.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "svc_settings.h"

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    /* 同步调用：面板亮度立刻跟手。svc 内部取的显示锁是递归的，而这里已经
       在 LVGL 任务里持有它，所以不会死锁。 */
    svc_settings_brightness_set((int)lv_slider_get_value(slider));
}

static void lang_toggle_cb(lv_event_t *e)
{
    (void)e;
    /* Cycle to the next language (wraps around); the broadcast triggers
       on_notify to refresh texts. */
    lv_i18n_lang_t next = (lv_i18n_lang_t)((lv_i18n_get_lang() + 1) % LV_I18N_LANG_COUNT);
    lv_i18n_set_lang(next);
}

static void goto_main_cb(lv_event_t *e)
{
    (void)e;
    lv_lib_pm_goto("wallpaper");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, LV_I18N_SETTINGS);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 40);

    lv_obj_t *bright_label = ui_i18n_label(screen, LV_I18N_BRIGHTNESS);
    lv_obj_align(bright_label, LV_ALIGN_CENTER, 0, -70);

    lv_obj_t *slider = lv_slider_create(screen);
    lv_obj_set_width(slider, 260);
    lv_slider_set_range(slider, 5, 100);
    /* 读服务层缓存，不访问硬件。svc 保证返回值在滑块范围内。 */
    lv_slider_set_value(slider, svc_settings_brightness_get(), LV_ANIM_OFF);
    lv_obj_align(slider, LV_ALIGN_CENTER, 0, -30);
    lv_obj_add_event_cb(slider, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *lang_btn = ui_button(screen, LV_I18N_LANGUAGE, lang_toggle_cb, NULL);
    lv_obj_align(lang_btn, LV_ALIGN_CENTER, 0, 40);

    lv_obj_t *back_btn = ui_button(screen, LV_I18N_BACK, goto_main_cb, NULL);
    lv_obj_align(back_btn, LV_ALIGN_CENTER, 0, 110);
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(lv_screen_active());
    }
}

const lv_lib_pm_page_t ui_page_settings = {
    .name = "settings",
    .build = build,
    .destroy = NULL,
    .on_notify = on_notify,
};
