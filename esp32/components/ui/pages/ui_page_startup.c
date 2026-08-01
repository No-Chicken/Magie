#include "ui_page_startup.h"
#include "ui_helpers.h"
#include "lv_lib_animation.h"

static void startup_done(void)
{
    lv_lib_pm_goto("main");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, LV_I18N_APP_TITLE);
    lv_obj_center(title);

    /* Fade the title in; jump to the main page when the animation finishes. */
    lv_lib_anim_startup(title, startup_done);
}

const lv_lib_pm_page_t ui_page_startup = {
    .name = "startup",
    .build = build,
    .destroy = NULL,
    .on_lang_changed = NULL,
};
