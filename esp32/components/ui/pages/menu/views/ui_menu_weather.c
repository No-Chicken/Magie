/* 移植 e8e8f72 纸艺场景；字体、导航和生命周期沿用原工程。 */
#include "ui_menu_views.h"
#include "ui_notify.h"
#include "svc_weather.h"
#include "weather_art/weather_art.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/misc/cache/instance/lv_image_header_cache.h"
#include <stdio.h>
#include <string.h>
#include <zlib.h>

typedef struct {
    lv_obj_t *primary, *secondary, *tertiary, *particles[6];
    uint8_t particle_count;
} weather_animation_targets_t;

typedef struct {
    lv_obj_t *root, *scene, *name, *temperature, *description, *metric, *demo;
    weather_animation_targets_t targets;
    lv_image_dsc_t art[WEATHER_ART_COUNT];
    svc_weather_status_t state;
    lv_timer_t *timer;
    uint32_t scene_started;
    uint8_t scene_index;
    bool scene_ready, resource_error;
} weather_view_t;

/* 退场旧树持有自己的图片描述符，直到控件实际删除才释放解码数据。 */
static weather_view_t *s_view;

static const lv_image_dsc_t *load_art(weather_view_t *view, weather_art_id_t id)
{
    lv_image_dsc_t *image = &view->art[id];
    if (image->data) return image;
    const weather_art_source_t *source = &weather_art_sources[id];
    uint8_t *pixels = lv_malloc(source->pixel_size);
    if (!pixels) { view->resource_error = true; return NULL; }
    uLongf size = source->pixel_size;
    if (uncompress(pixels, &size, source->data, source->compressed_size) != Z_OK ||
        size != source->pixel_size) {
        lv_free(pixels);
        view->resource_error = true;
        return NULL;
    }
    *image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888,
                   .w = source->width, .h = source->height, .stride = source->stride},
        .data_size = source->pixel_size, .data = pixels,
    };
    return image;
}

static lv_obj_t *image(weather_view_t *view, lv_obj_t *parent,
                       weather_art_id_t id, int32_t x, int32_t y)
{
    const lv_image_dsc_t *source = load_art(view, id);
    if (!source) return NULL;
    lv_obj_t *object = lv_image_create(parent);
    if (!object) { view->resource_error = true; return NULL; }
    lv_image_set_src(object, source);
    lv_obj_align(object, LV_ALIGN_CENTER, x, y);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

static void set_scale(lv_obj_t *object, uint32_t scale)
{
    if (object) lv_image_set_scale(object, scale);
}

/* 用页面自有 timer 驱动原动效；destroy 只需停 timer，旧树保持最后一帧。 */
static int32_t oscillate(uint32_t elapsed, uint32_t duration, uint32_t delay,
                         int32_t from, int32_t to)
{
    if (elapsed < delay) return from;
    uint32_t phase = (elapsed - delay) % (duration * 2);
    if (phase > duration) phase = duration * 2 - phase;
    lv_anim_t easing;
    lv_anim_init(&easing);
    lv_anim_set_values(&easing, from, to);
    lv_anim_set_duration(&easing, duration);
    easing.act_time = (int32_t)phase;
    return lv_anim_path_ease_in_out(&easing);
}

static void animate(lv_timer_t *timer)
{
    weather_view_t *view = lv_timer_get_user_data(timer);
    if (view != s_view || !ui_menu_host_active() || !view->scene_ready) return;
    const weather_animation_targets_t *targets = &view->targets;
    uint32_t elapsed = lv_tick_elaps(view->scene_started);
    if (view->scene_index == 0) {
        if (targets->primary) {
            lv_image_set_rotation(targets->primary, (elapsed % 6000) * 3600 / 6000);
            lv_image_set_scale(targets->primary, oscillate(elapsed, 1800, 0, 300, 317));
        }
    } else if (view->scene_index == 4) {
        if (targets->primary) lv_obj_set_style_translate_x(targets->primary,
            oscillate(elapsed, 1800, 0, -5, 5), 0);
        if (targets->secondary) lv_obj_set_style_opa(targets->secondary,
            oscillate(elapsed, 600, 400, LV_OPA_20, LV_OPA_COVER), 0);
    } else {
        if (targets->primary) lv_obj_set_style_translate_x(targets->primary,
            oscillate(elapsed, 2400, 0, -4, 4), 0);
        if (targets->secondary) lv_obj_set_style_translate_x(targets->secondary,
            oscillate(elapsed, 2800, 200, 4, -4), 0);
    }
    for (unsigned i = 0; i < targets->particle_count; ++i)
        if (targets->particles[i]) lv_obj_set_style_translate_y(targets->particles[i],
            oscillate(elapsed, 900 + i * 120, i * 90, 0, view->scene_index == 6 ? 5 : 14), 0);
}

static void build_scene(weather_view_t *view, lv_obj_t *parent, uint8_t scene)
{
    view->targets = (weather_animation_targets_t){0};
    lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (scene == 0U) {
        view->targets.primary =
            image(view, parent, WEATHER_ART_SUN_INTEGRATED, 0, 0);
        set_scale(view->targets.primary, 300U);
    } else if (scene == 1U) {
        view->targets.primary = image(view, parent, WEATHER_ART_SUN, -24, -12);
        view->targets.secondary =
            image(view, parent, WEATHER_ART_CLOUD_BRIGHT, 0, 12);
        view->targets.tertiary =
            image(view, parent, WEATHER_ART_CLOUD_SMALL, 56, -20);
        set_scale(view->targets.primary, 416U);
        set_scale(view->targets.secondary, 416U);
        set_scale(view->targets.tertiary, 416U);
    } else if (scene == 2U) {
        view->targets.primary =
            image(view, parent, WEATHER_ART_CLOUD_OVERCAST, -20, -10);
        view->targets.secondary =
            image(view, parent, WEATHER_ART_CLOUD_OVERCAST, 20, 16);
        set_scale(view->targets.primary, 416U);
        set_scale(view->targets.secondary, 416U);
    } else if (scene == 3U || scene == 4U) {
        view->targets.primary =
            image(view, parent, WEATHER_ART_CLOUD_STORM, 0, -18);
        set_scale(view->targets.primary, 416U);
        if (scene == 4U) {
            view->targets.secondary =
                image(view, parent, WEATHER_ART_LIGHTNING, 40, 26);
            set_scale(view->targets.secondary, 416U);
        }
        static const int32_t rain_x[] = {-48, -24, 0, 24, 48};
        static const int32_t rain_y[] = {35, 43, 35, 43, 35};
        for (uint8_t index = 0U; index < 5U; ++index) {
            view->targets.particles[index] =
                image(view, parent, WEATHER_ART_RAINDROP,
                      rain_x[index], rain_y[index]);
            set_scale(view->targets.particles[index], 288U);
        }
        view->targets.particle_count = 5U;
    } else if (scene == 5U) {
        view->targets.primary =
            image(view, parent, WEATHER_ART_CLOUD_BRIGHT, 0, -18);
        set_scale(view->targets.primary, 416U);
        static const int32_t snow_x[] = {-50, -30, -10, 10, 30, 50};
        static const int32_t snow_y[] = {32, 46, 36, 48, 36, 46};
        for (uint8_t index = 0U; index < 6U; ++index) {
            view->targets.particles[index] =
                image(view, parent, WEATHER_ART_SNOWFLAKE,
                      snow_x[index], snow_y[index]);
            set_scale(view->targets.particles[index], 288U);
        }
        view->targets.particle_count = 6U;
    } else if (scene == 6U) {
        view->targets.primary = image(view, parent, WEATHER_ART_FOG_FAR, 0, -24);
        view->targets.secondary = image(view, parent, WEATHER_ART_FOG_NEAR, -12, 12);
        set_scale(view->targets.primary, 400U);
        set_scale(view->targets.secondary, 400U);
        static const int32_t dust_x[] = {-44, -14, 16, 46};
        static const int32_t dust_y[] = {40, 46, 38, 48};
        for (uint8_t index = 0U; index < 4U; ++index) {
            view->targets.particles[index] =
                image(view, parent, WEATHER_ART_DUST,
                      dust_x[index], dust_y[index]);
            set_scale(view->targets.particles[index], 288U);
        }
        view->targets.particle_count = 4U;
    } else {
        view->targets.primary =
            image(view, parent, WEATHER_ART_CLOUD_BRIGHT, 0, 0);
        set_scale(view->targets.primary, 400U);
    }
    view->scene_started = lv_tick_get();
}



static void clear_scene(weather_view_t *view)
{
    /* 先删除全部图片控件，再清缓存并释放像素。 */
    lv_obj_clean(view->scene);
    for (unsigned i = 0; i < WEATHER_ART_COUNT; ++i) {
        if (!view->art[i].data) continue;
        lv_image_cache_drop(&view->art[i]);
        lv_image_header_cache_drop(&view->art[i]);
        lv_free((void *)view->art[i].data);
        view->art[i] = (lv_image_dsc_t){0};
    }
    view->targets = (weather_animation_targets_t){0};
    view->scene_ready = false;
    view->resource_error = false;
}

static void deleted(lv_event_t *event)
{
    weather_view_t *view = lv_event_get_user_data(event);
    if (view->timer) lv_timer_delete(view->timer);
    clear_scene(view);
    if (s_view == view) s_view = NULL;
    lv_free(view);
}

static void render(weather_view_t *view)
{
    static const uint32_t colors[] = {
        0x245B68, 0x465A70, 0x465A70, 0x24395A,
        0x24395A, 0x7097B5, 0x6D645A, 0x2B3440,
    };
    static const lv_i18n_key_t names[] = {
        LV_I18N_WEATHER_SUNNY, LV_I18N_WEATHER_PARTLY_CLOUDY,
        LV_I18N_WEATHER_CLOUDY, LV_I18N_WEATHER_RAIN,
        LV_I18N_WEATHER_STORM, LV_I18N_WEATHER_SNOW,
        LV_I18N_WEATHER_FOG, LV_I18N_WEATHER_WIND,
    };
    uint8_t scene = view->state.condition < 8 ? view->state.condition : 7;
    lv_obj_set_style_bg_color(view->root, lv_color_hex(colors[scene]), 0);
    if (!view->scene_ready || view->scene_index != scene) {
        clear_scene(view);
        build_scene(view, view->scene, scene);
        view->scene_index = scene;
        view->scene_ready = true;
    }
    if (view->resource_error && view->scene_ready) {
        clear_scene(view);
        view->resource_error = true;
    }
    ui_apply_font(view->name, UI_FONT_ROLE_TITLE);
    ui_apply_font(view->temperature, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(view->description, UI_FONT_ROLE_CAPTION);
    ui_apply_font(view->metric, UI_FONT_ROLE_CAPTION);
    ui_apply_font(view->demo, UI_FONT_ROLE_CAPTION);
    lv_label_set_text(view->demo, _(LV_I18N_MENU_DEMO));
    lv_label_set_text(view->name, _(view->resource_error ? LV_I18N_MENU_UNAVAILABLE : names[scene]));
    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%d C", (int)view->state.temperature_c);
    lv_label_set_text(view->temperature, view->resource_error ? "" : temperature);
    lv_label_set_text(view->description, view->resource_error ? "" : _(LV_I18N_WEATHER_CURRENT));
    lv_label_set_text(view->metric, view->resource_error ? "" : _(LV_I18N_WEATHER_UPDATED));
}

/* 点击演示文字换样例，不增加覆盖原纸艺布局的按钮。 */
static void refresh(lv_event_t *event)
{
    weather_view_t *view = s_view;
    if (!view || !ui_menu_host_active() || lv_event_get_target(event) != view->demo) return;
    if (svc_weather_sample(&view->state) == ESP_OK) render(view);
}

static lv_obj_t *label(lv_obj_t *parent, int width, int y, uint32_t color)
{
    lv_obj_t *object = lv_label_create(parent);
    if (!object) return NULL;
    lv_label_set_text(object, "");
    lv_obj_set_width(object, width);
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    lv_obj_align(object, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

static esp_err_t build(lv_obj_t *parent)
{
    if (!parent || s_view) return ESP_ERR_INVALID_STATE;
    weather_view_t *view = lv_malloc(sizeof(*view));
    if (!view) return ESP_ERR_NO_MEM;
    memset(view, 0, sizeof(*view));
    view->root = parent;
    view->scene = lv_obj_create(parent);
    if (!view->scene) { lv_free(view); return ESP_ERR_NO_MEM; }
    lv_obj_remove_style_all(view->scene);
    lv_obj_set_size(view->scene, lv_pct(100), lv_pct(100));
    /* 原版以整屏中心摆图片会覆盖温度；纸艺层上移，文字留在下方。 */
    lv_obj_set_y(view->scene, -51);
    lv_obj_remove_flag(view->scene, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(parent, deleted, LV_EVENT_DELETE, view);
    s_view = view;
    view->name = label(parent, 330, 40, 0xFFFFFF);
    view->temperature = label(parent, 330, 286, 0xFFFFFF);
    view->description = label(parent, 330, 344, 0xFFFFFF);
    view->metric = label(parent, 300, 377, 0xD8E4EE);
    view->demo = label(parent, 240, 415, 0xD8E4EE);
    if (!view->name || !view->temperature || !view->description ||
        !view->metric || !view->demo) return ESP_ERR_NO_MEM;
    lv_obj_add_flag(view->demo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(view->demo, refresh, LV_EVENT_CLICKED, NULL);
    esp_err_t result = svc_weather_sample(&view->state);
    if (result != ESP_OK) return result;
    render(view);
    view->timer = lv_timer_create(animate, 40, view);
    return view->timer ? ESP_OK : ESP_ERR_NO_MEM;
}

static void destroy(void)
{
    weather_view_t *view = s_view;
    if (!view) return;
    if (view->timer) { lv_timer_delete(view->timer); view->timer = NULL; }
    /* 图片还被退场旧树引用，实际释放交给 root 的 DELETE 回调。 */
    s_view = NULL;
}

static void notify(int id, const void *data)
{
    (void)data;
    if (s_view && id == UI_NOTIFY_LANG_CHANGED) render(s_view);
}

const ui_menu_view_t ui_menu_weather_view = {
    .build = build, .destroy = destroy, .notify = notify,
};
