#include "codex_usage_animation.h"

static void set_value(void *object, int32_t value)
{
    lv_arc_set_value(object, value);
}

void codex_usage_animation_arc(lv_obj_t *arc, int32_t percent)
{
    if (arc == NULL) return;
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, arc);
    lv_anim_set_exec_cb(&animation, set_value);
    lv_anim_set_values(&animation, 0, percent);
    lv_anim_set_duration(&animation, 420U);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    (void)lv_anim_start(&animation);
}
