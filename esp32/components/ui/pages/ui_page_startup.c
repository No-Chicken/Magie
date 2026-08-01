#include "ui_page_startup.h"
#include "ui_helpers.h"
#include "lv_lib_animation.h"

#define WALLPAPER_AUTOSTART_DELAY_MS 5000U

#if CONFIG_EEBADGE_WALLPAPER_AUTOSTART_DIAGNOSTICS
static void wallpaper_autostart_cb(lv_timer_t *timer)
{
    (void)timer;
    (void)lv_lib_pm_goto("wallpaper");
}
#endif

static void startup_done(void)
{
    (void)lv_lib_pm_goto("launcher");
#if CONFIG_EEBADGE_WALLPAPER_AUTOSTART_DIAGNOSTICS
    lv_timer_t *timer = lv_timer_create(
        wallpaper_autostart_cb,
        WALLPAPER_AUTOSTART_DELAY_MS, NULL);
    if (timer != NULL) {
        lv_timer_set_repeat_count(timer, 1);
    }
#endif
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    lv_obj_t *title = ui_title(screen, LV_I18N_APP_TITLE);
    lv_obj_center(title);

    /* Fade the title in; jump to Launcher when the animation finishes. */
    lv_lib_anim_startup(title, startup_done);
}

const lv_lib_pm_page_t ui_page_startup = {
    .name = "startup",
    .build = build,
    .destroy = NULL,
    .on_lang_changed = NULL,
};
