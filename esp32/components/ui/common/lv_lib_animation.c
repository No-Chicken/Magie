#include "lv_lib_animation.h"

static void opa_exec_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

void lv_lib_anim_fade_cancel(lv_obj_t *obj)
{
    if (obj) lv_anim_delete(obj, opa_exec_cb);
}

bool lv_lib_anim_fade_to(lv_obj_t *obj, lv_opa_t opa, uint32_t ms,
                         lv_anim_completed_cb_t done_cb, void *user_data)
{
    if (!obj) return false;
    lv_lib_anim_fade_cancel(obj);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, lv_obj_get_style_opa(obj, 0), opa);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_exec_cb(&a, opa_exec_cb);
    lv_anim_set_completed_cb(&a, done_cb);
    lv_anim_set_user_data(&a, user_data);
    return lv_anim_start(&a) != NULL;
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

void lv_lib_anim_slide_swap(lv_obj_t *out, lv_obj_t *in, int32_t distance,
                            uint32_t ms, lv_anim_completed_cb_t done_cb)
{
    if (!out || !in || distance == 0) {
        return;
    }

    /* in 先摆到屏幕外的起始位，再开始动。这里直接 set_x 而不走动画，是为了
       避免它在旧位置上先露一帧。 */
    lv_obj_set_x(in, distance);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, x_exec_cb);

    /* 旧的往反方向滑出。 */
    lv_anim_set_var(&a, out);
    lv_anim_set_values(&a, 0, -distance);
    lv_anim_start(&a);

    /* 新的滑到中央。completed_cb 只挂这一个，否则交换指针的逻辑会跑两遍。 */
    lv_anim_set_var(&a, in);
    lv_anim_set_values(&a, distance, 0);
    lv_anim_set_completed_cb(&a, done_cb);
    lv_anim_start(&a);
}

static void (*s_startup_done_cb)(void);
static void (*s_startup_progress_cb)(int);

static void startup_exec_cb(void *obj, int32_t value)
{
    opa_exec_cb(obj, value);
    if (s_startup_progress_cb) s_startup_progress_cb(value * 100 / LV_OPA_COVER);
}

void lv_lib_anim_startup_cancel(lv_obj_t *obj)
{
    if (obj) lv_anim_delete(obj, startup_exec_cb);
    s_startup_done_cb = NULL;
    s_startup_progress_cb = NULL;
}

static void startup_ready_cb(lv_anim_t *a)
{
    (void)a;
    if (s_startup_done_cb) {
        s_startup_done_cb();
    }
}

void lv_lib_anim_startup(lv_obj_t *obj, void (*done_cb)(void))
{
    (void)lv_lib_anim_startup_with_progress(obj, done_cb, NULL);
}

bool lv_lib_anim_startup_with_progress(lv_obj_t *obj, void (*done_cb)(void),
                                      void (*progress_cb)(int))
{
    if (!obj) return false;
    s_startup_done_cb = done_cb;
    s_startup_progress_cb = progress_cb;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_time(&a, 600);
    lv_anim_set_exec_cb(&a, startup_exec_cb);
    lv_anim_set_ready_cb(&a, startup_ready_cb);
    return lv_anim_start(&a) != NULL;
}
