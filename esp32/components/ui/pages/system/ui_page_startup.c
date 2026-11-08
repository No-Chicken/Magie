#include "ui_page_startup.h"
#include "ui_helpers.h"
#include "lv_lib_animation.h"
#include "svc_settings.h"
#include "esp_log.h"

typedef struct {
    lv_image_dsc_t image;
    int x, y;
    uint32_t color;
} boot_sprite_t;

#include "magie_boot_assets.inc"

enum { SLOT = 96, HOME_AT_MS = 3500 };
static const boot_sprite_t *const strip[] = {&charm, &play, &diy, &bolt, &heart};
static const boot_sprite_t *const lettering[] = {&word, &spark, &caption};
static lv_obj_t *s_stage;
static lv_obj_t *s_reels[3][2];
static lv_obj_t *s_letters[3];
static lv_timer_t *s_timer;
static uint32_t s_started;

static void brightness_progress(int progress)
{
    if (svc_settings_brightness_startup_apply(progress) != ESP_OK)
        ESP_LOGW("startup", "brightness update failed");
}

static void set_sprite(lv_obj_t *obj, const boot_sprite_t *sprite, int offset)
{
    if (lv_image_get_src(obj) != &sprite->image) {
        lv_image_set_src(obj, &sprite->image);
        lv_obj_set_style_image_recolor(obj, lv_color_hex(sprite->color), 0);
    }
    lv_obj_set_pos(obj, sprite->x, sprite->y + offset);
}

static void draw_frame(uint32_t ms)
{
    for (int reel = 0; reel < 3; reel++) {
        int duration = 1000 + 350 * reel;
        int travel = (5 + reel) * SLOT;
        int elapsed = LV_CLAMP(0, (int)ms - 350, duration);
        int remaining = duration - elapsed;
        /* 二次减速，终点恰好落在对应图标上。 */
        int pos = travel - (int)((int64_t)travel * remaining * remaining / (duration * duration));
        for (int row = 0; row < 2; row++) {
            int index = (pos / SLOT + row) % (sizeof(strip) / sizeof(strip[0]));
            set_sprite(s_reels[reel][row], strip[index], row * SLOT - pos % SLOT);
        }
    }
    static const int starts[] = {2050, 2320, 2500};
    for (int i = 0; i < 3; i++) {
        int progress = LV_CLAMP(0, (int)ms - starts[i], 300);
        lv_obj_set_style_image_opa(s_letters[i], progress * LV_OPA_COVER / 300, 0);
    }
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    uint32_t ms = lv_tick_elaps(s_started);
    if (ms >= HOME_AT_MS) {
        lv_lib_pm_goto("home");
        return;
    }
    draw_frame(ms);
}

static void screen_loaded(lv_event_t *event)
{
    (void)event;
    s_started = lv_tick_get();
    s_timer = lv_timer_create(tick, 30, NULL);
    if (!s_timer) {
        lv_lib_pm_goto("home");
        return;
    }
    if (!lv_lib_anim_startup_with_progress(s_stage, NULL, brightness_progress)) {
        lv_obj_set_style_opa(s_stage, LV_OPA_COVER, 0);
        brightness_progress(100);
    }
}

static void destroy(void)
{
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    lv_lib_anim_startup_cancel(s_stage);
    s_stage = NULL;
    brightness_progress(100);
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_stage = lv_obj_create(screen);
    lv_obj_remove_style_all(s_stage);
    lv_obj_set_size(s_stage, 466, 466);
    lv_obj_remove_flag(s_stage, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_opa(s_stage, LV_OPA_TRANSP, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *window = lv_obj_create(s_stage);
        lv_obj_remove_style_all(window);
        lv_obj_set_pos(window, 65 + 120 * i, 108);
        lv_obj_set_size(window, SLOT, SLOT);
        lv_obj_remove_flag(window, LV_OBJ_FLAG_SCROLLABLE);
        for (int j = 0; j < 2; j++)
            s_reels[i][j] = lv_image_create(window);
        s_letters[i] = lv_image_create(s_stage);
        set_sprite(s_letters[i], lettering[i], 0);
    }
    draw_frame(0);
    lv_obj_add_event_cb(screen, screen_loaded, LV_EVENT_SCREEN_LOADED, NULL);
}

const lv_lib_pm_page_t ui_page_startup = {
    .name = "startup",
    .build = build,
    .destroy = destroy,
    .on_notify = NULL,
};
