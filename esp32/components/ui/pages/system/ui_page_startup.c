#include "ui_page_startup.h"
#include "ui_helpers.h"
#include "lv_lib_animation.h"
#include "svc_settings.h"
#include "esp_log.h"

static lv_obj_t *s_title;

static void brightness_progress(int progress)
{
    if (svc_settings_brightness_startup_apply(progress) != ESP_OK)
        ESP_LOGW("startup", "brightness update failed");
}

static void startup_done_async(void *arg);

static void startup_done(void)
{
    lv_lib_pm_goto("home");
}

static void startup_done_async(void *arg)
{
    (void)arg;
    startup_done();
}

static void screen_loaded(lv_event_t *event)
{
    (void)event;
    ESP_LOGI("startup", "fade start: brightness 0 -> %d", svc_settings_brightness_get());
    /* 首屏已加载，初始动画值仍为 0，避免点亮 LVGL 的默认空屏。 */
    if (!lv_lib_anim_startup_with_progress(s_title, startup_done, brightness_progress)) {
        /* 仅覆盖 LVGL 可返回失败的配置；malloc 断言开启时仍遵循框架断言策略。 */
        lv_obj_set_style_opa(s_title, LV_OPA_COVER, 0);
        brightness_progress(100);
        if (lv_async_call(startup_done_async, NULL) != LV_RESULT_OK)
            ESP_LOGW("startup", "animation unavailable, keeping startup visible");
    }
}

static void destroy(void)
{
    lv_lib_anim_startup_cancel(s_title);
    lv_async_call_cancel(startup_done_async, NULL);
    s_title = NULL;
    brightness_progress(100);
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);

    s_title = ui_title(screen, LV_I18N_APP_TITLE);
    lv_obj_center(s_title);
    lv_obj_set_style_opa(s_title, LV_OPA_TRANSP, 0);

    /* 把标题淡入；动画结束时跳到主页。 */
    lv_obj_add_event_cb(screen, screen_loaded, LV_EVENT_SCREEN_LOADED, NULL);
}

const lv_lib_pm_page_t ui_page_startup = {
    .name = "startup",
    .build = build,
    .destroy = destroy,
    .on_notify = NULL,
};
