#include "weather_animation.h"

#include <stddef.h>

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

void weather_animation_start(const weather_animation_targets_t *targets,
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

void weather_animation_stop(const weather_animation_targets_t *targets)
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
