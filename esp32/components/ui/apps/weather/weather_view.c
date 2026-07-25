#include "weather_view.h"

#include <stdio.h>

#include "ui_fonts.h"
#include "weather_animation.h"
#include "weather_paper_assets.h"

static weather_animation_targets_t s_targets;

static uint32_t theme_color(uint8_t theme)
{
    static const uint32_t colors[] = {
        0x245B68, 0x465A70, 0x24395A, 0x7097B5, 0x6D645A, 0x2B3440,
    };
    return theme < sizeof(colors) / sizeof(colors[0])
               ? colors[theme]
               : colors[5];
}

static lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *source,
                       int32_t x, int32_t y)
{
    lv_obj_t *object = lv_image_create(parent);
    if (object == NULL) {
        return NULL;
    }
    lv_image_set_src(object, source);
    lv_obj_align(object, LV_ALIGN_CENTER, x, y);
    lv_obj_remove_flag(
        object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE |
                    LV_OBJ_FLAG_GESTURE_BUBBLE);
    return object;
}

static void set_scale(lv_obj_t *object, uint32_t scale)
{
    if (object != NULL) {
        lv_image_set_scale(object, scale);
    }
}

static void build_scene(lv_obj_t *parent, uint8_t scene)
{
    s_targets = (weather_animation_targets_t){0};
    lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    if (scene == 0U) {
        s_targets.primary =
            image(parent, &weather_paper_sun_integrated, 0, 0);
        set_scale(s_targets.primary, 448U);
    } else if (scene == 1U) {
        s_targets.primary = image(parent, &weather_paper_sun, -24, -12);
        s_targets.secondary =
            image(parent, &weather_paper_cloud_bright, 0, 12);
        s_targets.tertiary =
            image(parent, &weather_paper_cloud_small, 56, -20);
        set_scale(s_targets.primary, 416U);
        set_scale(s_targets.secondary, 416U);
        set_scale(s_targets.tertiary, 416U);
    } else if (scene == 2U) {
        s_targets.primary =
            image(parent, &weather_paper_cloud_overcast, -20, -10);
        s_targets.secondary =
            image(parent, &weather_paper_cloud_overcast, 20, 16);
        set_scale(s_targets.primary, 416U);
        set_scale(s_targets.secondary, 416U);
    } else if (scene == 3U || scene == 4U) {
        s_targets.primary =
            image(parent, &weather_paper_cloud_storm, 0, -18);
        set_scale(s_targets.primary, 416U);
        if (scene == 4U) {
            s_targets.secondary =
                image(parent, &weather_paper_lightning, 40, 26);
            set_scale(s_targets.secondary, 416U);
        }
        static const int32_t rain_x[] = {-48, -24, 0, 24, 48};
        static const int32_t rain_y[] = {35, 43, 35, 43, 35};
        for (uint8_t index = 0U; index < 5U; ++index) {
            s_targets.particles[index] =
                image(parent, &weather_paper_raindrop,
                      rain_x[index], rain_y[index]);
            set_scale(s_targets.particles[index], 288U);
        }
        s_targets.particle_count = 5U;
    } else if (scene == 5U) {
        s_targets.primary =
            image(parent, &weather_paper_cloud_bright, 0, -18);
        set_scale(s_targets.primary, 416U);
        static const int32_t snow_x[] = {-50, -30, -10, 10, 30, 50};
        static const int32_t snow_y[] = {32, 46, 36, 48, 36, 46};
        for (uint8_t index = 0U; index < 6U; ++index) {
            s_targets.particles[index] =
                image(parent, &weather_paper_snowflake,
                      snow_x[index], snow_y[index]);
            set_scale(s_targets.particles[index], 288U);
        }
        s_targets.particle_count = 6U;
    } else if (scene == 6U) {
        s_targets.primary = image(parent, &weather_paper_fog_far, 0, -24);
        s_targets.secondary = image(parent, &weather_paper_fog_near, -12, 12);
        set_scale(s_targets.primary, 400U);
        set_scale(s_targets.secondary, 400U);
        static const int32_t dust_x[] = {-44, -14, 16, 46};
        static const int32_t dust_y[] = {40, 46, 38, 48};
        for (uint8_t index = 0U; index < 4U; ++index) {
            s_targets.particles[index] =
                image(parent, &weather_paper_dust,
                      dust_x[index], dust_y[index]);
            set_scale(s_targets.particles[index], 288U);
        }
        s_targets.particle_count = 4U;
    } else {
        s_targets.primary =
            image(parent, &weather_paper_cloud_bright, 0, 0);
        set_scale(s_targets.primary, 400U);
    }
    weather_animation_start(&s_targets, scene);
}

static void gesture_cb(ui_gesture_t direction, void *context)
{
    const weather_view_callbacks_t *callbacks = context;
    if (callbacks != NULL && callbacks->gesture != NULL) {
        callbacks->gesture(direction, callbacks->context);
    }
}

static void close_cb(lv_event_t *event)
{
    const weather_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    if (callbacks != NULL && callbacks->close != NULL) {
        callbacks->close(callbacks->context);
    }
}

bool weather_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *sun = image(parent, &weather_paper_sun, -14, -16);
    lv_obj_t *cloud =
        image(parent, &weather_paper_cloud_bright, 0, 16);
    weather_animation_targets_t targets = {
        .primary = sun,
        .secondary = cloud,
    };
    static const int32_t rain_x[] = {-42, 0, 42};
    static const int32_t rain_y[] = {50, 54, 50};
    for (uint8_t index = 0U; index < 3U; ++index) {
        targets.particles[index] =
            image(parent, &weather_paper_raindrop,
                  rain_x[index], rain_y[index]);
    }
    targets.particle_count = 3U;
    weather_animation_start(&targets, 1U);
    return true;
}

bool weather_view_render(lv_obj_t *parent,
                         const app_ui_weather_state_t *state,
                         const weather_view_callbacks_t *callbacks)
{
    if (parent == NULL || state == NULL || callbacks == NULL) {
        return false;
    }
    lv_obj_set_style_bg_color(parent, lv_color_hex(theme_color(state->theme)), 0);
    build_scene(parent, state->scene_index);

    lv_obj_t *name = lv_label_create(parent);
    lv_label_set_text(name, state->name);
    lv_obj_set_style_text_font(name, UI_FONT_28, 0);
    lv_obj_set_style_text_color(name, lv_color_white(), 0);
    lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 44);

    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%d C",
             (int)state->temperature_c);
    lv_obj_t *temp = lv_label_create(parent);
    lv_label_set_text(temp, temperature);
    lv_obj_set_style_text_font(temp, UI_FONT_58, 0);
    lv_obj_set_style_text_color(temp, lv_color_white(), 0);
    lv_obj_align(temp, LV_ALIGN_TOP_MID, 0, 244);

    lv_obj_t *description = lv_label_create(parent);
    lv_label_set_text(description, state->description);
    lv_obj_set_width(description, 330);
    lv_label_set_long_mode(description, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(description, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(description, UI_FONT_18, 0);
    lv_obj_set_style_text_color(description, lv_color_white(), 0);
    lv_obj_align(description, LV_ALIGN_TOP_MID, 0, 319);

    lv_obj_t *metric = lv_label_create(parent);
    lv_label_set_text(metric, state->metric);
    lv_obj_set_width(metric, 300);
    lv_label_set_long_mode(metric, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(metric, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(metric, UI_FONT_16, 0);
    lv_obj_set_style_text_color(metric, lv_color_hex(0xD8E4EE), 0);
    lv_obj_align(metric, LV_ALIGN_TOP_MID, 0, 362);

    for (uint8_t index = 0U; index < state->scene_count; ++index) {
        lv_obj_t *dot = lv_obj_create(parent);
        lv_obj_set_size(dot, index == state->scene_index ? 8 : 5,
                        index == state->scene_index ? 8 : 5);
        lv_obj_align(dot, LV_ALIGN_TOP_MID,
                     (int32_t)index * 18 -
                         (int32_t)(state->scene_count - 1U) * 9,
                     419);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(
            dot, index == state->scene_index ? LV_OPA_COVER : LV_OPA_30, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
    }
    (void)gesture_router_attach(parent, gesture_cb, (void *)callbacks);
    lv_obj_add_event_cb(parent, close_cb, LV_EVENT_LONG_PRESSED,
                        (void *)callbacks);
    return true;
}

void weather_view_stop(void)
{
    weather_animation_stop(&s_targets);
    s_targets = (weather_animation_targets_t){0};
}
