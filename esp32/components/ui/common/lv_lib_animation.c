#include "lv_lib_animation.h"

static void opa_exec_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

void lv_lib_anim_fade_in(lv_obj_t *obj, uint32_t ms)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&a, ms);
    lv_anim_set_exec_cb(&a, opa_exec_cb);
    lv_anim_start(&a);
}

static void x_exec_cb(void *obj, int32_t v) { lv_obj_set_x((lv_obj_t *)obj, v); }
static void y_exec_cb(void *obj, int32_t v) { lv_obj_set_y((lv_obj_t *)obj, v); }

void lv_lib_anim_slide_in(lv_obj_t *obj, lv_lib_anim_dir_t dir, uint32_t ms)
{
    lv_obj_update_layout(obj);
    int32_t target_x = lv_obj_get_x(obj);
    int32_t target_y = lv_obj_get_y(obj);
    int32_t w = lv_display_get_horizontal_resolution(NULL);
    int32_t h = lv_display_get_vertical_resolution(NULL);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_time(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);

    switch (dir) {
    case LV_LIB_ANIM_DIR_LEFT:
        lv_anim_set_values(&a, -w, target_x);
        lv_anim_set_exec_cb(&a, x_exec_cb);
        break;
    case LV_LIB_ANIM_DIR_RIGHT:
        lv_anim_set_values(&a, w, target_x);
        lv_anim_set_exec_cb(&a, x_exec_cb);
        break;
    case LV_LIB_ANIM_DIR_TOP:
        lv_anim_set_values(&a, -h, target_y);
        lv_anim_set_exec_cb(&a, y_exec_cb);
        break;
    case LV_LIB_ANIM_DIR_BOTTOM:
        lv_anim_set_values(&a, h, target_y);
        lv_anim_set_exec_cb(&a, y_exec_cb);
        break;
    }
    lv_anim_start(&a);
}

static void (*s_startup_done_cb)(void);

static void startup_ready_cb(lv_anim_t *a)
{
    (void)a;
    if (s_startup_done_cb) {
        s_startup_done_cb();
    }
}

void lv_lib_anim_startup(lv_obj_t *obj, void (*done_cb)(void))
{
    s_startup_done_cb = done_cb;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&a, 600);
    lv_anim_set_exec_cb(&a, opa_exec_cb);
    lv_anim_set_ready_cb(&a, startup_ready_cb);
    lv_anim_start(&a);
}
