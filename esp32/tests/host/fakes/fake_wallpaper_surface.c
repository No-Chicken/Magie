#include "lv_lib_animation.h"

static void slide_x(void *object, int32_t value)
{
    lv_obj_set_x(object, value);
}

void lv_lib_anim_slide_swap(
    lv_obj_t *out, lv_obj_t *in, int32_t distance,
    uint32_t duration_ms, lv_anim_completed_cb_t done_cb)
{
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_duration(&animation, duration_ms);
    lv_anim_set_exec_cb(&animation, slide_x);
    lv_anim_set_var(&animation, out);
    lv_anim_set_values(&animation, 0, -distance);
    (void)lv_anim_start(&animation);
    lv_anim_set_var(&animation, in);
    lv_anim_set_values(&animation, distance, 0);
    lv_anim_set_ready_cb(&animation, done_cb);
    (void)lv_anim_start(&animation);
}
