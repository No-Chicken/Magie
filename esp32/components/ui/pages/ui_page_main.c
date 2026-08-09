#include "ui_page_main.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include <stdio.h>

static lv_obj_t *s_counter_label = NULL;
static int32_t   s_counter_value = 0;

static void refresh_counter(void)
{
    if (s_counter_label) {
        lv_label_set_text_fmt(s_counter_label, "%s: %ld",
                              lv_i18n_get(LV_I18N_COUNTER), (long)s_counter_value);
    }
}

static void goto_settings_cb(lv_event_t *e)
{
    (void)e;
    lv_lib_pm_goto("settings");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, LV_I18N_APP_TITLE);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -70);

    s_counter_label = ui_label(screen, "");
    lv_obj_align(s_counter_label, LV_ALIGN_CENTER, 0, -10);
    refresh_counter();

    lv_obj_t *btn = ui_button(screen, LV_I18N_SETTINGS, goto_settings_cb, NULL);
    lv_obj_align(btn, LV_ALIGN_CENTER, 0, 60);
}

static void destroy(void)
{
    s_counter_label = NULL;   /* screen (and its children) freed by the manager */
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED) {
        return;
    }
    ui_retranslate(lv_screen_active());  /* title + settings button */
    refresh_counter();                   /* mixed dynamic+i18n text, refreshed by hand */
}

void ui_page_main_set_counter(int32_t value)
{
    s_counter_value = value;
    refresh_counter();
}

const lv_lib_pm_page_t ui_page_main = {
    .name = "main",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
