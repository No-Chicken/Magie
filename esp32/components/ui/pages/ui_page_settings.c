#include "ui_page_settings.h"
#include "ui_helpers.h"
#include "bsp_eebadge.h"

static lv_obj_t *s_title = NULL;
static lv_obj_t *s_bright_label = NULL;
static lv_obj_t *s_lang_btn_label = NULL;
static lv_obj_t *s_back_btn_label = NULL;

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    bsp_display_brightness_set((int)lv_slider_get_value(slider));
}

static void lang_toggle_cb(lv_event_t *e)
{
    (void)e;
    /* Flip language; the broadcast triggers on_lang_changed to refresh texts. */
    lv_i18n_set_lang(lv_i18n_get_lang() == LV_I18N_LANG_EN ? LV_I18N_LANG_ZH : LV_I18N_LANG_EN);
}

static void goto_main_cb(lv_event_t *e)
{
    (void)e;
    lv_lib_pm_goto("main");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    s_title = ui_title(screen, LV_I18N_SETTINGS);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 40);

    s_bright_label = ui_label(screen, lv_i18n_get(LV_I18N_BRIGHTNESS));
    lv_obj_align(s_bright_label, LV_ALIGN_CENTER, 0, -70);

    lv_obj_t *slider = lv_slider_create(screen);
    lv_obj_set_width(slider, 260);
    lv_slider_set_range(slider, 5, 100);
    int cur = bsp_display_brightness_get();
    lv_slider_set_value(slider, cur > 0 ? cur : 100, LV_ANIM_OFF);
    lv_obj_align(slider, LV_ALIGN_CENTER, 0, -30);
    lv_obj_add_event_cb(slider, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *lang_btn = ui_button(screen, LV_I18N_LANGUAGE, lang_toggle_cb, NULL);
    lv_obj_align(lang_btn, LV_ALIGN_CENTER, 0, 40);
    s_lang_btn_label = lv_obj_get_child(lang_btn, 0);

    lv_obj_t *back_btn = ui_button(screen, LV_I18N_BACK, goto_main_cb, NULL);
    lv_obj_align(back_btn, LV_ALIGN_CENTER, 0, 110);
    s_back_btn_label = lv_obj_get_child(back_btn, 0);
}

static void destroy(void)
{
    s_title = s_bright_label = s_lang_btn_label = s_back_btn_label = NULL;
}

static void on_lang_changed(void)
{
    if (s_title)         lv_label_set_text(s_title, lv_i18n_get(LV_I18N_SETTINGS));
    if (s_bright_label)  lv_label_set_text(s_bright_label, lv_i18n_get(LV_I18N_BRIGHTNESS));
    if (s_lang_btn_label) lv_label_set_text(s_lang_btn_label, lv_i18n_get(LV_I18N_LANGUAGE));
    if (s_back_btn_label) lv_label_set_text(s_back_btn_label, lv_i18n_get(LV_I18N_BACK));
}

const lv_lib_pm_page_t ui_page_settings = {
    .name = "settings",
    .build = build,
    .destroy = destroy,
    .on_lang_changed = on_lang_changed,
};
