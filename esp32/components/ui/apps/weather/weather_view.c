#include "weather_view.h"

#include <stdio.h>

#include "ui_fonts.h"
#include "weather_animation.h"
#include "weather_paper_assets.h"

static weather_animation_targets_t s_targets;
static lv_obj_t *s_hold_arc;
static lv_obj_t *s_hold_label;
static lv_obj_t *s_hold_target;
static const weather_view_callbacks_t *s_hold_callbacks;
static bool s_hold_pressed;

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
        object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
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

static void hold_event_cb(lv_event_t *event)
{
    const weather_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    if (callbacks == NULL) {
        return;
    }
    switch (lv_event_get_code(event)) {
        case LV_EVENT_PRESSED:
            if (!s_hold_pressed && callbacks->hold_begin != NULL) {
                s_hold_pressed = true;
                callbacks->hold_begin(callbacks->context);
            }
            break;
        case LV_EVENT_RELEASED:
            if (s_hold_pressed) {
                s_hold_pressed = false;
                if (callbacks->hold_release != NULL) {
                    callbacks->hold_release(callbacks->context);
                }
            }
            break;
        case LV_EVENT_PRESS_LOST:
        case LV_EVENT_INDEV_RESET:
        case LV_EVENT_CANCEL:
            if (s_hold_pressed) {
                s_hold_pressed = false;
                if (callbacks->hold_cancel != NULL) {
                    callbacks->hold_cancel(callbacks->context);
                }
            }
            break;
        default:
            break;
    }
}

static void register_hold_events(
    lv_obj_t *target, const weather_view_callbacks_t *callbacks)
{
    (void)lv_obj_remove_event_cb_with_user_data(
        target, hold_event_cb, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESSED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_RELEASED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESS_LOST, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_INDEV_RESET, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_CANCEL, (void *)callbacks);
    s_hold_target = target;
    s_hold_callbacks = callbacks;
    s_hold_pressed = false;
}

static void unregister_hold_events(void)
{
    if (s_hold_target != NULL && s_hold_callbacks != NULL &&
        lv_obj_is_valid(s_hold_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_hold_target, hold_event_cb, (void *)s_hold_callbacks);
    }
    s_hold_target = NULL;
    s_hold_callbacks = NULL;
    s_hold_pressed = false;
}

static bool create_hold_overlay(lv_obj_t *parent)
{
    s_hold_arc = lv_arc_create(parent);
    if (s_hold_arc == NULL) {
        return false;
    }
    lv_obj_set_size(s_hold_arc, 420, 420);
    lv_obj_center(s_hold_arc);
    lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(
        s_hold_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s_hold_arc, 0, 100);
    lv_arc_set_rotation(s_hold_arc, 270);
    lv_arc_set_value(s_hold_arc, 0);
    lv_obj_set_style_arc_opa(
        s_hold_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        s_hold_arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        s_hold_arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        s_hold_arc, true, LV_PART_INDICATOR);
    lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);

    s_hold_label = lv_label_create(parent);
    if (s_hold_label == NULL) {
        lv_obj_delete(s_hold_arc);
        s_hold_arc = NULL;
        return false;
    }
    lv_obj_set_size(s_hold_label, 260, 28);
    lv_label_set_long_mode(s_hold_label, LV_LABEL_LONG_DOT);
    lv_label_set_text(s_hold_label, "Hold to exit 0%");
    lv_obj_set_style_text_align(s_hold_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_hold_label, UI_FONT_18, 0);
    lv_obj_set_style_text_color(s_hold_label, lv_color_white(), 0);
    lv_obj_align(s_hold_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
    return true;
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
    const bool error = state->status == APP_UI_WEATHER_STATUS_ERROR;
    lv_obj_set_style_bg_color(parent, lv_color_hex(theme_color(state->theme)), 0);
    if (!error) {
        build_scene(parent, state->condition);
    }

    lv_obj_t *name = lv_label_create(parent);
    lv_label_set_text(name, error ? "Weather unavailable" : state->name);
    lv_obj_set_size(name, 330, 36);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(name, UI_FONT_28, 0);
    lv_obj_set_style_text_color(name, lv_color_white(), 0);
    lv_obj_align(name, error ? LV_ALIGN_CENTER : LV_ALIGN_TOP_MID,
                 0, error ? 0 : 44);

    char temperature[16];
    if (error) {
        temperature[0] = '\0';
    } else {
        snprintf(temperature, sizeof(temperature), "%d C",
                 (int)state->temperature_c);
    }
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

    if (!create_hold_overlay(parent)) {
        return false;
    }
    register_hold_events(parent, callbacks);
    return true;
}

void weather_view_set_hold_progress(bool active, uint8_t percent)
{
    if (s_hold_arc == NULL || s_hold_label == NULL ||
        !lv_obj_is_valid(s_hold_arc) ||
        !lv_obj_is_valid(s_hold_label)) {
        return;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    lv_arc_set_value(s_hold_arc, percent);
    char label[32];
    if (percent == 100U) {
        (void)snprintf(label, sizeof(label), "%s", "Release to exit");
    } else {
        (void)snprintf(label, sizeof(label), "Hold to exit %u%%",
                       (unsigned int)percent);
    }
    lv_label_set_text(s_hold_label, label);
    if (active) {
        lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_hold_arc);
        lv_obj_move_foreground(s_hold_label);
    } else {
        lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
    }
}

void weather_view_stop(void)
{
    weather_animation_stop(&s_targets);
    unregister_hold_events();
    s_targets = (weather_animation_targets_t){0};
    s_hold_arc = NULL;
    s_hold_label = NULL;
}
