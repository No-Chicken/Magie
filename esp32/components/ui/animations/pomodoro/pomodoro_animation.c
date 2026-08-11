#include "pomodoro_animation.h"

static void set_value(void *object, int32_t value)
{
    lv_arc_set_value(object, value);
}

void pomodoro_animation_progress(lv_obj_t *arc, int32_t value)
{
    if (arc == NULL) {
        return;
    }
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, arc);
    lv_anim_set_exec_cb(&animation, set_value);
    lv_anim_set_values(&animation, lv_arc_get_value(arc), value);
    lv_anim_set_duration(&animation, 180U);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    (void)lv_anim_start(&animation);
}

void pomodoro_animation_stop(lv_obj_t *arc)
{
    if (arc != NULL) {
        (void)lv_anim_delete(arc, set_value);
    }
}
