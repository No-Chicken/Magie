#include "ui_menu_host.h"
#include "ui_menu_root.h"
#include "views/ui_menu_views.h"
#include "ui_notify.h"
#include "ui_apps_mobile_dialog.h"
#include "esp_log.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <stdlib.h>
#include <math.h>

static const char *TAG = "ui_menu_host";
#define STACK_CAPACITY 4
static lv_obj_t *s_host;
static lv_obj_t *s_child;
static const ui_menu_view_t *s_stack[STACK_CAPACITY];
static unsigned s_depth;
static bool s_active;
static void (*s_home_cb)(void);
static void (*s_swipe_cb)(bool);
static lv_obj_t *s_handle;
static lv_indev_t *s_pointer;
static lv_point_t s_press;
static bool s_swipe_tracking, s_return_pending;
static bool s_handle_press;
static lv_obj_t *s_elastic;
static bool s_horizontal_claimed;
static int s_edge_side, s_edge_y, s_edge_distance;
static lv_obj_t *s_locked_target;
#define ELASTIC_W 104
#define ELASTIC_H 208
static uint8_t s_edge_mask[ELASTIC_W * ELASTIC_H];
static const lv_image_dsc_t s_edge_image = {
    .header = {.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_A8,
               .w=ELASTIC_W, .h=ELASTIC_H, .stride=ELASTIC_W},
    .data_size=sizeof(s_edge_mask), .data=s_edge_mask
};

static void release_target(void)
{
    if (s_locked_target) lv_obj_remove_flag(s_locked_target, LV_OBJ_FLAG_PRESS_LOCK);
    s_locked_target = NULL;
}

static void elastic_value(void *obj, int32_t value)
{
    s_edge_distance = value;
    if (value > 0) {
        float width = 94.0f * value / (value + 65.0f);
        float half = 74.0f + width * .25f;
        for (int row=0; row<ELASTIC_H; ++row) {
            float y=s_edge_y-ELASTIC_H/2+row;
            float t=(row-ELASTIC_H/2)/half;
            float edge=233-sqrtf(fmaxf(0,233*233-(y-233)*(y-233)));
            float bound=edge+width*(1-t*t)*(1-t*t);
            for (int col=0; col<ELASTIC_W; ++col) {
                float x=s_edge_side>0 ? col : ELASTIC_W-1-col;
                float alpha=fabsf(t)>=1 ? 0 : LV_CLAMP(0, bound-x, 1);
                s_edge_mask[row*ELASTIC_W+col]=(uint8_t)(alpha*255);
            }
        }
        lv_image_cache_drop(&s_edge_image);
    }
    lv_obj_invalidate(obj);
}

/* 阻尼拉伸；边缘始终相连，左右箭头均指向屏幕内部。 */
static void elastic_draw(lv_event_t *e)
{
    if (s_edge_distance <= 0) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(s_elastic, &a);
    float width = 94.0f * s_edge_distance / (s_edge_distance + 65.0f);
    lv_draw_image_dsc_t image;
    lv_draw_image_dsc_init(&image);
    image.src=&s_edge_image;
    image.recolor=lv_color_hex(s_edge_distance>=64 ? 0x505761 : 0x373C44);
    image.recolor_opa=LV_OPA_COVER;
    int x0=a.x1+(s_edge_side>0 ? 0 : 466-ELASTIC_W);
    int y0=a.y1+s_edge_y-ELASTIC_H/2;
    lv_area_t rect={x0,y0,x0+ELASTIC_W-1,y0+ELASTIC_H-1};
    lv_draw_image(layer,&image,&rect);
    if (width < 15) return;
    float edge = 233 - sqrtf(233*233 - (s_edge_y-233)*(s_edge_y-233));
    float x = edge + width * .63f;
    x = a.x1 + (s_edge_side > 0 ? x : 466-x);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_white(); line.width = 3;
    line.round_start = line.round_end = 1;
    line.opa = (lv_opa_t)LV_MIN(255, width * 255 / 35);
    line.p1 = (lv_point_precise_t){(lv_value_precise_t)(x-4*s_edge_side), a.y1+s_edge_y-8};
    line.p2 = (lv_point_precise_t){(lv_value_precise_t)(x+4*s_edge_side), a.y1+s_edge_y};
    lv_draw_line(layer, &line);
    line.p1 = line.p2;
    line.p2 = (lv_point_precise_t){(lv_value_precise_t)(x-4*s_edge_side), a.y1+s_edge_y+8};
    lv_draw_line(layer, &line);
}

static void elastic_done(lv_anim_t *a);
static int32_t elastic_recoil(const lv_anim_t *a)
{
    float t = (float)a->act_time / a->duration;
    return t >= 1 ? 0 : (int32_t)(a->start_value * expf(-6*t) * fabsf(cosf(5*t)));
}

static void elastic_hide(bool animate)
{
    if (!s_elastic) return;
    lv_anim_delete(s_elastic, elastic_value);
    if (!animate || s_edge_distance <= 0) { elastic_value(s_elastic, 0); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_elastic);
    lv_anim_set_values(&a, s_edge_distance, 0);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_exec_cb(&a, elastic_value);
    lv_anim_set_path_cb(&a, elastic_recoil);
    lv_anim_set_completed_cb(&a, elastic_done);
    lv_anim_start(&a);
}
typedef enum { RETURN_LAUNCHER, RETURN_PARENT, RETURN_HOME } return_action_t;
static return_action_t s_return_action;

static void pointer_cb(lv_event_t *e);
static const ui_menu_view_t *current(void);
static bool return_to_launcher_now(void);

/* Returning from an input callback must not delete the object whose event LVGL
 * is still dispatching. The release barrier also covers the newly shown root. */
static void return_to_launcher(void *unused)
{
    (void)unused;
    s_return_pending = false;
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return;
    if (!s_active || !current() || current()->busy || current()->block_swipe) return;
    if (s_return_action == RETURN_PARENT) ui_menu_host_pop();
    else if (s_return_action == RETURN_HOME) ui_menu_host_go_home();
    else return_to_launcher_now();
}

static void elastic_done(lv_anim_t *a)
{
    (void)a;
    if (s_return_pending)
        s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
}

static void cancel_pointer(void)
{
    s_pointer = NULL;
    s_swipe_tracking = false;
    s_horizontal_claimed = false;
    release_target();
    elastic_hide(false);
    if (s_return_pending) lv_async_call_cancel(return_to_launcher, NULL);
    s_return_pending = false;
}

static void bind_pointer(lv_obj_t *obj, bool bind)
{
    if (bind) {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE))
            lv_obj_add_event_cb(obj, pointer_cb, LV_EVENT_ALL, NULL);
    } else lv_obj_remove_event_cb(obj, pointer_cb);
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        bind_pointer(lv_obj_get_child(obj, i), bind);
}

static const ui_menu_view_t *current(void)
{
    return s_depth ? s_stack[s_depth - 1] : NULL;
}

/* A gesture starting in an editor's vertical control belongs to that control
 * for the entire press, including an infinite roller at a wrap boundary. */
static bool owns_vertical_scroll(lv_obj_t *target)
{
    for (lv_obj_t *obj = target; obj && obj != s_host; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_check_type(obj, &lv_roller_class)) return true;
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) &&
            (lv_obj_get_scroll_dir(obj) & LV_DIR_VER) &&
            (lv_obj_get_scroll_top(obj) > 0 || lv_obj_get_scroll_bottom(obj) > 0)) return true;
    }
    return false;
}

static void pointer_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return;
    if (!s_active || !current() || current()->busy || current()->block_swipe || s_return_pending) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        cancel_pointer();
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    lv_indev_t *indev = lv_event_get_indev(e);
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;

    switch (code) {
    case LV_EVENT_PRESSED:
        elastic_hide(false);
        s_horizontal_claimed = false;
        release_target();
        if (current()->horizontal_back && !lv_obj_has_flag(lv_event_get_target_obj(e), LV_OBJ_FLAG_PRESS_LOCK)) {
            s_locked_target = lv_event_get_target_obj(e);
            lv_obj_add_flag(s_locked_target, LV_OBJ_FLAG_PRESS_LOCK);
        }
        s_pointer = indev;
        s_handle_press = lv_event_get_target_obj(e) == s_handle;
        s_swipe_tracking = !(s_handle_press && current()->downward_back && s_swipe_cb) &&
            (current()->horizontal_back || !owns_vertical_scroll(lv_event_get_target_obj(e)));
        lv_indev_get_point(indev, &s_press);
        break;
    case LV_EVENT_PRESSING:
        if (s_swipe_tracking && s_pointer == indev) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            int32_t dx = abs((int)(point.x - s_press.x));
            int32_t dy = point.y - s_press.y;
            if (current()->downward_back) {
                if (dy >= 48 && dy > dx * 2) {
                    s_swipe_tracking = false;
                    s_return_action = s_handle_press ? RETURN_HOME : RETURN_PARENT;
                    lv_indev_wait_release(indev);
                    s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
                } else if ((dx >= 12 || abs((int)dy) >= 12) && dy <= dx * 2)
                    s_swipe_tracking = false;
                break;
            }
            if (current()->horizontal_back) {
                bool home = s_handle_press && dy >= 48 && dy > dx * 2;
                if (home && !s_horizontal_claimed) {
                    s_swipe_tracking = false;
                    s_return_action = RETURN_HOME;
                    lv_indev_wait_release(indev);
                    s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
                } else if (s_horizontal_claimed || (dx >= 12 && dx > abs((int)dy) * 2)) {
                    if (!s_horizontal_claimed) {
                        s_horizontal_claimed = true;
                        s_edge_side = point.x > s_press.x ? 1 : -1;
                        lv_area_t area; lv_obj_get_coords(s_host, &area);
                        s_edge_y = LV_CLAMP(100, s_press.y-area.y1, 366);
                    }
                    int distance = (point.x-s_press.x)*s_edge_side;
                    elastic_value(s_elastic, LV_CLAMP(0, distance, 320));
                    lv_obj_remove_state(lv_event_get_target_obj(e), LV_STATE_PRESSED);
                } else if (!s_handle_press && abs((int)dy) >= 12 && abs((int)dy) > dx) {
                    /* 一旦交给纵向列表，横向抖动不能再触发返回。 */
                    s_swipe_tracking = false;
                }
                break;
            }
            /* Once horizontal/downward intent is clear, never reinterpret this
             * press as Back. Codex retains its own horizontal pointer route. */
            if ((dx >= 12 && dx > abs((int)dy)) || dy >= 12) {
                s_swipe_tracking = false;
            } else if (dy <= -48 && -dy > dx * 2) {
                s_swipe_tracking = false;
                s_return_action = RETURN_LAUNCHER;
                lv_indev_wait_release(indev);
                s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
            }
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (s_pointer == indev) {
            bool back = code == LV_EVENT_RELEASED && s_horizontal_claimed && s_edge_distance >= 64;
            int distance = s_edge_distance;
            if (s_horizontal_claimed) lv_indev_reset(indev, NULL);
            s_edge_distance = distance;
            s_pointer = NULL;
            s_swipe_tracking = false;
            s_horizontal_claimed = false;
            release_target();
            if (back) {
                s_return_action = RETURN_PARENT;
                s_return_pending = true;
            }
            elastic_hide(true);
        }
        break;
    default: break;
    }
}

static void update_swipe(void)
{
    bool blocked = current() && current()->block_swipe;
    if (s_handle) {
        if (blocked) lv_obj_add_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
    }
    /* Launcher scrolling and the app hall's handle use the vertical Sheet.
     * Editors keep their local return gestures and vertical controls. */
    if (s_swipe_cb) s_swipe_cb(!blocked &&
        (s_depth == 0 || (current()->downward_back && !current()->busy)));
}

void ui_menu_host_set_swipe_cb(void (*cb)(bool enabled))
{
    s_swipe_cb = cb;
    update_swipe();
}

void ui_menu_host_go_home(void)
{
    if (s_active && s_home_cb) s_home_cb();
}

/* 只在局部导航时删 child；全局 destroy 时 widget 必须留给 screen 动画。 */
static void unmount(bool delete_widgets)
{
    cancel_pointer();
    if (s_child) bind_pointer(s_child, false);
    const ui_menu_view_t *view = current();
    if (view && view->destroy) view->destroy();
    if (delete_widgets && s_child) lv_obj_delete(s_child);
    s_child = NULL;
}

static esp_err_t mount(const ui_menu_view_t *view)
{
    s_child = lv_obj_create(s_host);
    lv_obj_remove_style_all(s_child);
    lv_obj_set_size(s_child, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_child, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    esp_err_t err = view->build(s_child);
    if (err != ESP_OK) {
        if (view->destroy) view->destroy();
        lv_obj_delete(s_child);
        s_child = NULL;
    } else bind_pointer(s_child, true);
    return err;
}

static void activate(ui_menu_id_t id)
{
    if (!s_active || s_depth) return;
    switch (id) {
    case UI_MENU_HOME: if (s_home_cb) s_home_cb(); break;
    case UI_MENU_SETTINGS: ui_menu_host_push(&ui_menu_settings_view); break;
    case UI_MENU_GAMES: ui_menu_host_push(&ui_menu_games_view); break;
    case UI_MENU_TRANSFER: ui_menu_host_push(&ui_menu_transfer_view); break;
    default: break;
    }
}

esp_err_t ui_menu_host_create(lv_obj_t *parent, void (*home_cb)(void))
{
    if (!parent || s_host) return ESP_ERR_INVALID_STATE;
    s_home_cb = home_cb;
    s_host = lv_obj_create(parent);
    lv_obj_remove_style_all(s_host);
    lv_obj_set_size(s_host, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_host, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_host, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_host, LV_OPA_COVER, 0);
    if (ui_menu_root_create(s_host, activate) != ESP_OK) {
        ui_menu_host_destroy();
        return ESP_ERR_NO_MEM;
    }
    /* 热区放在 child 之后的固定前景层；子页每次 mount 后移到它下面。 */
    lv_obj_t *handle = lv_obj_create(s_host);
    s_handle = handle;
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, 120, 64);
    lv_obj_align(handle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(handle, pointer_cb, LV_EVENT_ALL, NULL);
    lv_obj_t *line = lv_obj_create(handle);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, 64, 6);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_set_style_radius(line, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_elastic = lv_obj_create(s_host);
    lv_obj_remove_style_all(s_elastic);
    lv_obj_set_size(s_elastic, 466, 466);
    lv_obj_remove_flag(s_elastic, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_elastic, elastic_draw, LV_EVENT_DRAW_MAIN, NULL);
    return ESP_OK;
}

esp_err_t ui_menu_host_push(const ui_menu_view_t *view)
{
    if (!s_host || !s_active || !view || !view->build) return ESP_ERR_INVALID_STATE;
    if (s_depth == STACK_CAPACITY) return ESP_ERR_NO_MEM;
    unmount(true);
    ui_menu_root_show(false);
    esp_err_t err = mount(view);
    if (err != ESP_OK) {
        /* 构建失败统一回根，不留下已卸载页面的半截历史。 */
        s_depth = 0;
        update_swipe();
        ui_menu_root_show(true);
        ui_menu_root_set_active(s_active);
        ESP_LOGE(TAG, "view build failed: %s", esp_err_to_name(err));
        return err;
    }
    s_stack[s_depth++] = view;
    update_swipe();
    lv_obj_move_to_index(s_child, 1); /* Root=0, Child=1, Handle=2 */
    return ESP_OK;
}

void ui_menu_host_pop(void)
{
    if (!s_host || !s_depth) return;
    unmount(true);
    s_stack[--s_depth] = NULL;
    if (s_depth && mount(current()) == ESP_OK) {
        update_swipe();
        lv_obj_move_to_index(s_child, 1);
        return;
    }
    s_depth = 0;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

void ui_menu_host_reset(void)
{
    if (!s_host) return;
    /* 清子页和待执行动作，不清用户的菜单选择。 */
    ui_menu_root_set_active(false);
    unmount(true);
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

static bool return_to_launcher_now(void)
{
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return false;
    if (!s_active || !current() || current()->busy || current()->block_swipe) return false;
    /* Unlike KEY Back, an upward swipe closes the complete App/editor stack.
     * Preserve the root's selected item and keep the Sheet at BOTTOM. */
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev))
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(indev);
    ui_menu_host_reset();
    return true;
}

void ui_menu_host_destroy(void)
{
    s_active = false;
    unmount(false);
    ui_menu_root_destroy();
    if (s_handle) lv_obj_remove_event_cb(s_handle, pointer_cb);
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    if (s_elastic) lv_obj_remove_event_cb(s_elastic, elastic_draw);
    lv_image_cache_drop(&s_edge_image);
    s_elastic = NULL;
    s_host = NULL;
    s_home_cb = NULL;
    s_handle = NULL;
    s_swipe_cb = NULL;
}

void ui_menu_host_set_active(bool active)
{
    s_active = active && s_host;
    if (!s_active) cancel_pointer();
    ui_menu_root_set_active(s_active && s_depth == 0);
}

bool ui_menu_host_active(void) { return s_active; }
bool ui_menu_host_busy(void) { return current() && current()->busy; }

bool ui_menu_host_back(void)
{
    if (!s_active || !s_depth) return false;
    /* 忙碌视图自行决定能否取消，不能绕过它直接销毁资源。 */
    if (current()->busy) {
        if (current()->notify) current()->notify(UI_NOTIFY_KEY_SHORT, NULL);
    } else ui_menu_host_pop();
    return true;
}

void ui_menu_host_notify(int id, const void *data)
{
    if (!s_host) return;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(s_host);
        ui_menu_root_retranslate();
    }
    const ui_menu_view_t *view = current();
    if (view && view->notify) view->notify(id, data);
}
