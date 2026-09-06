/* Paper scene geometry and animations restored from 88c6ab1 weather_view.c
 * and weather_animation.c. Navigation and lifetime belong to main MenuHost. */
#include "ui_menu_weather.h"
#include "app_bridge.h"
#include "ui_notify.h"
#include "ui_app_visual.h"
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
    app_ui_weather_state_t state;
    uint32_t sequence;
    uint8_t scene_index;
    bool has_state, scene_ready, resource_error, opened;
} weather_view_t;

/* Old screen trees can briefly outlive destroy during Home transitions. Their
 * scene owns its decoded pixels until the actual object deletion callback. */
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

static void translate_x(void *object, int32_t value)
{
    lv_obj_set_style_translate_x(object, value, 0);
}

static void translate_y(void *object, int32_t value)
{
    lv_obj_set_style_translate_y(object, value, 0);
}

static void rotate(void *object, int32_t value)
{
    lv_image_set_rotation(object, value);
}

static void scale(void *object, int32_t value)
{
    lv_image_set_scale(object, (uint32_t)value);
}

static void opacity(void *object, int32_t value)
{
    lv_obj_set_style_opa(object, (lv_opa_t)value, 0);
}

static void start(lv_obj_t *object, lv_anim_exec_xcb_t callback,
                  int32_t from, int32_t to, uint32_t duration,
                  uint32_t delay)
{
    if (object == NULL) {
        return;
    }
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, object);
    lv_anim_set_exec_cb(&animation, callback);
    lv_anim_set_values(&animation, from, to);
    lv_anim_set_duration(&animation, duration);
    lv_anim_set_delay(&animation, delay);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_in_out);
    lv_anim_set_reverse_duration(&animation, duration);
    lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
    (void)lv_anim_start(&animation);
}

static void start_linear_loop(lv_obj_t *object, lv_anim_exec_xcb_t callback,
                              int32_t from, int32_t to, uint32_t duration)
{
    if (object == NULL) {
        return;
    }
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, object);
    lv_anim_set_exec_cb(&animation, callback);
    lv_anim_set_values(&animation, from, to);
    lv_anim_set_duration(&animation, duration);
    lv_anim_set_path_cb(&animation, lv_anim_path_linear);
    lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
    (void)lv_anim_start(&animation);
}

static void weather_animation_start(const weather_animation_targets_t *targets,
                             uint8_t scene_index)
{
    if (targets == NULL) {
        return;
    }
    if (scene_index == 0U) {
        start_linear_loop(targets->primary, rotate, 0, 3600, 6000U);
        start(targets->primary, scale, 448, 473, 1800U, 0U);
    } else if (scene_index == 4U) {
        start(targets->primary, translate_x, -5, 5, 1800U, 0U);
        start(targets->secondary, opacity, LV_OPA_20, LV_OPA_COVER, 600U, 400U);
    } else {
        start(targets->primary, translate_x, -4, 4, 2400U, 0U);
        if (targets->secondary != NULL) {
            start(targets->secondary, translate_x, 4, -4, 2800U, 200U);
        }
    }
    for (uint8_t index = 0U; index < targets->particle_count; ++index) {
        start(targets->particles[index], translate_y, 0,
              scene_index == 6U ? 5 : 14, 900U + index * 120U,
              index * 90U);
    }
}

static void weather_animation_stop(const weather_animation_targets_t *targets)
{
    if (targets == NULL) {
        return;
    }
    if (targets->primary != NULL) {
        (void)lv_anim_delete(targets->primary, NULL);
    }
    if (targets->secondary != NULL) {
        (void)lv_anim_delete(targets->secondary, NULL);
    }
    if (targets->tertiary != NULL) {
        (void)lv_anim_delete(targets->tertiary, NULL);
    }
    for (uint8_t index = 0U; index < targets->particle_count; ++index) {
        if (targets->particles[index] != NULL) {
            (void)lv_anim_delete(targets->particles[index], NULL);
        }
    }
}

static void build_scene(weather_view_t *view, lv_obj_t *parent, uint8_t scene)
{
    view->targets = (weather_animation_targets_t){0};
    lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (scene == 0U) {
        view->targets.primary =
            image(view, parent, WEATHER_ART_SUN_INTEGRATED, 0, 0);
        set_scale(view->targets.primary, 448U);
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
    weather_animation_start(&view->targets, scene);
}



static void clear_scene(weather_view_t *view)
{
    weather_animation_stop(&view->targets);
    /* Delete all LVGL users before invalidating the descriptor or pixel data. */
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
    clear_scene(view);
    if (s_view == view) s_view = NULL;
    lv_free(view);
}

static void fonts(weather_view_t *view)
{
    lv_obj_set_style_text_font(view->name, ui_app_font(28), 0);
    lv_obj_set_style_text_font(view->temperature, ui_app_font(58), 0);
    lv_obj_set_style_text_font(view->description, ui_app_font(18), 0);
    lv_obj_set_style_text_font(view->metric, ui_app_font(16), 0);
    lv_obj_set_style_text_font(view->demo, ui_app_font(16), 0);
}

static void render(weather_view_t *view)
{
    static const uint32_t colors[] = {
        0x245B68, 0x465A70, 0x24395A, 0x7097B5, 0x6D645A, 0x2B3440,
    };
    const app_ui_weather_state_t *state = &view->state;
    bool error = view->has_state && state->status != APP_UI_WEATHER_STATUS_READY;
    uint8_t scene = state->condition < 8U ? state->condition : 7U;
    unsigned theme = state->theme < 6U ? state->theme : 5U;
    lv_obj_set_style_bg_color(view->root, lv_color_hex(colors[theme]), 0);
    if (view->has_state && !error) {
        if (!view->scene_ready || view->scene_index != scene) {
            clear_scene(view);
            build_scene(view, view->scene, scene);
            view->scene_index = scene;
            view->scene_ready = true;
        }
        error = view->resource_error;
    } else if (view->scene_ready) clear_scene(view);
    if (error && view->scene_ready) {
        clear_scene(view);
        view->resource_error = true;
    }
    fonts(view);
    lv_label_set_text(view->demo, lv_i18n_get(LV_I18N_APPS_DEMO));
    lv_label_set_text(view->name, !view->has_state ? lv_i18n_get(LV_I18N_APPS_LOADING) :
                      error ? lv_i18n_get(LV_I18N_APPS_UNAVAILABLE) : state->name);
    lv_obj_align(view->name, error || !view->has_state ? LV_ALIGN_CENTER : LV_ALIGN_TOP_MID,
                 0, error || !view->has_state ? 0 : 44);
    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%d C", (int)state->temperature_c);
    bool ready = view->has_state && !error;
    lv_label_set_text(view->temperature, ready ? temperature : "");
    lv_label_set_text(view->description, ready ? state->description : "");
    lv_label_set_text(view->metric, ready ? state->metric : "");
}

void ui_menu_weather_state(const app_ui_msg_t *message)
{
    weather_view_t *view = s_view;
    if (!view || !ui_menu_host_active() || !message ||
        message->version != APP_UI_MSG_VERSION || message->size != sizeof(*message) ||
        message->app_id != APP_ID_WEATHER || message->type != APP_UI_STATE_WEATHER ||
        (view->has_state && (int32_t)(message->sequence - view->sequence) < 0)) return;
    view->state = message->payload.weather;
    /* Bridge messages are bounded records, never trusted as C strings. */
    view->state.name[sizeof(view->state.name) - 1] = '\0';
    view->state.description[sizeof(view->state.description) - 1] = '\0';
    view->state.metric[sizeof(view->state.metric) - 1] = '\0';
    view->sequence = message->sequence;
    view->has_state = true;
    render(view);
}

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER, type);
    command.payload.open_app.app_id = APP_ID_WEATHER;
    return app_ui_command_post(&command);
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
    if (!ui_app_fonts_init()) return ESP_ERR_NO_MEM;
    if (!parent || s_view) return ESP_ERR_INVALID_STATE;
    weather_view_t *view = lv_malloc(sizeof(*view));
    if (!view) return ESP_ERR_NO_MEM;
    memset(view, 0, sizeof(*view));
    view->root = parent;
    view->scene = lv_obj_create(parent);
    if (!view->scene) { lv_free(view); return ESP_ERR_NO_MEM; }
    lv_obj_remove_style_all(view->scene);
    lv_obj_set_size(view->scene, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(view->scene, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(parent, deleted, LV_EVENT_DELETE, view);
    s_view = view;
    view->name = label(parent, 330, 44, 0xFFFFFF);
    view->temperature = label(parent, 330, 244, 0xFFFFFF);
    view->description = label(parent, 330, 319, 0xFFFFFF);
    view->metric = label(parent, 300, 362, 0xD8E4EE);
    view->demo = label(parent, 240, 401, 0xD8E4EE);
    if (!view->name || !view->temperature || !view->description ||
        !view->metric || !view->demo) return ESP_ERR_NO_MEM;
    lv_obj_set_height(view->name, 36);
    render(view);
    esp_err_t result = send(APP_UI_CMD_OPEN_APP);
    if (result == ESP_OK) {
        view->opened = true;
        result = send(APP_UI_CMD_REQUEST_STATE);
    }
    if (result != ESP_OK) {
        view->has_state = true;
        view->state.status = APP_UI_WEATHER_STATUS_ERROR;
        render(view);
    }
    return ESP_OK;
}

static void destroy(void)
{
    weather_view_t *view = s_view;
    if (!view) return;
    weather_animation_stop(&view->targets);
    if (view->opened) (void)send(APP_UI_CMD_CLOSE_APP);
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
