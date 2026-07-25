#include "page_startup.h"
#include "ui_helpers.h"
#include "lv_lib_animation.h"

static void startup_done(void)
{
    pm_goto("launcher");
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, I18N_APP_TITLE);
    lv_obj_center(title);

    /* Fade the title in; jump to the main page when the animation finishes. */
    anim_startup(title, startup_done);
}

const pm_page_t page_startup = {
    .name = "startup",
    .build = build,
    .destroy = NULL,
    .on_lang_changed = NULL,
};
